// Generates the order file for the capacity test. The same arguments always
// give the same orders.
//
// Usage: generate_orders <out.bin> <orders>
#include "Constants.h"
#include "Order.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kSeed = 0x17CAE5E4;
constexpr uint64_t kBasePrice = 10000;
constexpr uint64_t kTick = 2;
constexpr int kPriceLevels = 500;
constexpr int kClientsPerRole = 512;

// Thousands of orders rest at any time, so the cost of finding and cancelling
// one of them dominates, as it does on a real exchange.
constexpr size_t kTargetResting = 20'000;
constexpr int kMarketPercent = 4;

// The roles use separate client ids, so takers and makers never self-trade.
enum class Role : uint32_t { Maker = 0, Taker = 1, Canceller = 2 };

uint32_t ClientId(Role role, uint32_t local) { return static_cast<uint32_t>(role) << 10 | local; }

uint64_t MidPrice(uint16_t instrument) { return kBasePrice * instrument; }

class OrderGenerator {
public:
  std::vector<Order> Generate(size_t count) {
    orders_.reserve(count);
    while (orders_.size() < count) {
      const bool is_deep = resting_.size() >= kTargetResting;
      const int roll = static_cast<int>(rng_() % 100);
      const auto instrument = static_cast<uint16_t>(1 + rng_() % NUM_INSTRUMENTS);
      const Side side = (rng_() % 2) ? Side::BUY : Side::SELL;

      if (!is_deep)
        AddResting(instrument, side);
      else if (roll < kMarketPercent)
        AddMarket(instrument, side);
      else
        CancelRandom();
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

  // A limit order on its own side of the market, so that it rests.
  void AddResting(uint16_t instrument, Side side) {
    const uint32_t client = ClientId(Role::Maker, rng_() % kClientsPerRole);
    const uint64_t offset = (1 + rng_() % kPriceLevels) * kTick;
    Order &order = Append(OrderType::LIMIT, instrument, side, client);
    order.price = side == Side::BUY ? MidPrice(instrument) - offset : MidPrice(instrument) + offset;
    order.quantity = RandomQuantity();
    resting_.push_back(order);
  }

  void AddMarket(uint16_t instrument, Side side) {
    const uint32_t client = ClientId(Role::Taker, rng_() % kClientsPerRole);
    Order &order = Append(OrderType::MARKET, instrument, side, client);
    order.price = MidPrice(instrument);
    order.quantity = RandomQuantity();
  }

  // The target may have been filled already, as on a real exchange.
  void CancelRandom() {
    const size_t index = std::uniform_int_distribution<size_t>(0, resting_.size() - 1)(rng_);
    const Order target = resting_[index];
    resting_[index] = resting_.back();
    resting_.pop_back();
    Append(OrderType::CANCEL, target.instrument_id, target.side,
           ClientId(Role::Canceller, target.client_id))
        .price = target.sequence_id;
  }

  uint32_t RandomQuantity() {
    std::lognormal_distribution<double> quantity(std::log(10.0), 0.6);
    return static_cast<uint32_t>(std::clamp(static_cast<int>(quantity(rng_)), 1, 40));
  }

  std::mt19937 rng_{kSeed};
  std::vector<Order> orders_;
  std::vector<Order> resting_; // sent and not yet cancelled
};

} // namespace

int main(int argc, char **argv) {
  if (argc != 3) {
    std::cerr << "Usage: generate_orders <out.bin> <orders>\n";
    return 2;
  }
  const std::vector<Order> orders = OrderGenerator().Generate(std::stoul(argv[2]));

  std::ofstream file(argv[1], std::ios::binary);
  file.write(reinterpret_cast<const char *>(orders.data()),
             static_cast<std::streamsize>(orders.size() * sizeof(Order)));
  file.close();
  if (!file) {
    std::cerr << "Could not write " << argv[1] << "\n";
    return 1;
  }
  std::cout << "[GenerateOrders] " << orders.size() << " orders written to " << argv[1] << "\n";
}
