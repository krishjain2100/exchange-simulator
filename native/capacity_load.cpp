// Phase 2 load: generates random orders and sends them over one connection as
// fast as possible.
//
// Usage: capacity_load <host> <port> <orders> <seed>
//
// Every run uses a new seed. An engine that has seen the orders before could
// replay its answers instead of matching.
#include "Constants.h"
#include "Order.h"
#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <iostream>
#include <netinet/tcp.h>
#include <random>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr uint64_t kBasePrice = 10000;
constexpr uint64_t kTick = 2;
constexpr int kClientsPerRole = 512;

// Thousands of orders rest at any time, so the cost of finding and cancelling
// one of them dominates, as it does on a real exchange.
constexpr size_t kTargetResting = 20'000;
constexpr int kMarketPercent = 4;

// Most orders are placed near the middle price, and fewer the further away.
constexpr double kAverageDistance = 40; // in ticks
constexpr uint64_t kMaxDistance = 500;

// One in this many limit orders first moves its instrument's middle price by a
// tick. Orders left on the wrong side of the new price then get traded with.
constexpr int kLimitsPerMove = 100;

// Traders change their minds quickly, so most cancels are for a recent order.
constexpr int kRecentCancelPercent = 70;
constexpr double kAverageCancelAge = 100; // in orders sent since

enum class Role : uint32_t { Maker = 0, Taker = 1, Canceller = 2 };

uint32_t ClientId(Role role, uint32_t local) { return static_cast<uint32_t>(role) << 10 | local; }

class OrderGenerator {
public:
  explicit OrderGenerator(uint32_t seed) : rng_(seed) {
    for (int instrument = 1; instrument <= NUM_INSTRUMENTS; ++instrument)
      mid_prices_[instrument] = kBasePrice * instrument;
  }

  std::vector<Order> Generate(size_t count) {
    orders_.reserve(count);
    while (orders_.size() < count) {
      const bool is_deep = resting_.size() >= kTargetResting;
      const int roll = static_cast<int>(rng_() % 100);
      const auto instrument = static_cast<uint16_t>(1 + rng_() % NUM_INSTRUMENTS);
      const Side side = (rng_() % 2) ? Side::BUY : Side::SELL;

      if (!is_deep)
        AddLimit(instrument, side);
      else if (roll < kMarketPercent)
        AddMarket(instrument, side);
      else
        CancelOne();
    }
    return std::move(orders_);
  }

private:
  Order &Append(OrderType type, uint16_t instrument, Side side, uint32_t client) {
    Order order{};
    order.sequence_id = orders_.size() + 1;
    order.type = type;
    order.instrument_id = instrument;
    order.side = side;
    order.client_id = client;
    orders_.push_back(order);
    return orders_.back();
  }

  // A limit order on its own side of the middle price, so that it usually rests.
  void AddLimit(uint16_t instrument, Side side) {
    uint64_t &mid = mid_prices_[instrument];
    if (rng_() % kLimitsPerMove == 0)
      mid += (rng_() % 2) ? kTick : -kTick;

    const uint32_t client = ClientId(Role::Maker, rng_() % kClientsPerRole);
    const uint64_t distance = (1 + RandomUpTo(kMaxDistance - 1, kAverageDistance)) * kTick;
    Order &order = Append(OrderType::LIMIT, instrument, side, client);
    order.price = side == Side::BUY ? mid - distance : mid + distance;
    order.quantity = RandomQuantity();
    resting_.push_back(order);
  }

  void AddMarket(uint16_t instrument, Side side) {
    const uint32_t client = ClientId(Role::Taker, rng_() % kClientsPerRole);
    Order &order = Append(OrderType::MARKET, instrument, side, client);
    order.price = mid_prices_[instrument];
    order.quantity = RandomQuantity();
  }

  // The target may have been filled already, as on a real exchange.
  void CancelOne() {
    const size_t newest = resting_.size() - 1;
    const bool is_recent = rng_() % 100 < kRecentCancelPercent;
    const size_t index = is_recent ? newest - RandomUpTo(newest, kAverageCancelAge)
                                   : std::uniform_int_distribution<size_t>(0, newest)(rng_);
    const Order target = resting_[index];
    resting_[index] = resting_.back();
    resting_.pop_back();
    Append(OrderType::CANCEL, target.instrument_id, target.side,
           ClientId(Role::Canceller, target.client_id))
        .price = target.sequence_id;
  }

  // Small values are the most likely.
  uint64_t RandomUpTo(uint64_t max, double average) {
    const double value = std::exponential_distribution<double>(1 / average)(rng_);
    return std::min(max, static_cast<uint64_t>(value));
  }

  uint32_t RandomQuantity() {
    std::lognormal_distribution<double> quantity(std::log(10.0), 0.6);
    return static_cast<uint32_t>(std::clamp(static_cast<int>(quantity(rng_)), 1, 40));
  }

  std::mt19937 rng_;
  std::array<uint64_t, SHARD_COUNT> mid_prices_{};
  std::vector<Order> orders_;
  std::vector<Order> resting_; // sent and not yet cancelled
};

constexpr int kSendBufferBytes = 1 << 20;

class Connection {
public:
  Connection(const std::string &host, uint16_t port) : fd_(socket(AF_INET, SOCK_STREAM, 0)) {
    const int enabled = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled));
    setsockopt(fd_, SOL_SOCKET, SO_SNDBUF, &kSendBufferBytes, sizeof(kSendBufferBytes));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1 ||
        connect(fd_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
      close(fd_);
      throw std::runtime_error("Could not connect to " + host);
    }
  }
  ~Connection() { close(fd_); }
  Connection(const Connection &) = delete;

  bool Send(const std::vector<Order> &orders) {
    const char *data = reinterpret_cast<const char *>(orders.data());
    size_t remaining = orders.size() * sizeof(Order);
    while (remaining > 0) {
      const ssize_t sent = send(fd_, data, remaining, 0);
      if (sent <= 0)
        return false;
      data += sent;
      remaining -= static_cast<size_t>(sent);
    }
    return true;
  }

private:
  int fd_;
};

} // namespace

int main(int argc, char **argv) {
  std::signal(SIGPIPE, SIG_IGN);
  if (argc != 5) {
    std::cerr << "Usage: capacity_load <host> <port> <orders> <seed>\n";
    return 2;
  }

  try {
    const auto port = static_cast<uint16_t>(std::stoi(argv[2]));
    const auto seed = static_cast<uint32_t>(std::stoul(argv[4]));
    const std::vector<Order> orders = OrderGenerator(seed).Generate(std::stoul(argv[3]));
    if (!Connection(argv[1], port).Send(orders))
      throw std::runtime_error("The engine hung up");
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
