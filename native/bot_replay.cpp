// Phase 2 load: replays a recorded order file.
//
// Usage: bot_replay <host> <port> <file.bin> --paced <orders_per_sec> <duration_ms>
//        bot_replay <host> <port> <file.bin> --sequential
//
// --paced spreads the orders over parallel sessions at a steady total rate.
// --sequential sends the file over one connection as fast as possible, so that
// every run delivers exactly the same sequence.
#include "Order.h"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <netinet/tcp.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kPacedSessions = 32;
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
  ~Connection() {
    if (fd_ >= 0)
      close(fd_);
  }
  Connection(Connection &&other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
  Connection(const Connection &) = delete;

  bool Send(const Order *orders, size_t count) {
    const char *data = reinterpret_cast<const char *>(orders);
    size_t remaining = count * sizeof(Order);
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

std::vector<Order> LoadOrders(const std::string &path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file)
    throw std::runtime_error("Could not open " + path);
  const auto size = static_cast<size_t>(file.tellg());
  if (size == 0 || size % sizeof(Order) != 0)
    throw std::runtime_error(path + " is not an order file");

  std::vector<Order> orders(size / sizeof(Order));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char *>(orders.data()), static_cast<std::streamsize>(size)))
    throw std::runtime_error("Could not read " + path);
  return orders;
}

size_t ReplaySequential(const std::string &host, uint16_t port,
                        const std::vector<Order> &orders) {
  if (!Connection(host, port).Send(orders.data(), orders.size()))
    throw std::runtime_error("The engine hung up");
  return orders.size();
}

size_t ReplayPaced(const std::string &host, uint16_t port, const std::vector<Order> &orders,
                   int orders_per_sec, std::chrono::milliseconds duration) {
  std::vector<Connection> connections;
  for (int i = 0; i < kPacedSessions; ++i)
    connections.emplace_back(host, port);

  // A client always uses the same session, so a cancel never overtakes the
  // order it refers to.
  std::vector<std::vector<Order>> orders_by_session(kPacedSessions);
  for (const Order &order : orders)
    orders_by_session[order.client_id % kPacedSessions].push_back(order);

  const auto interval =
      std::chrono::nanoseconds(std::chrono::seconds(1)) * kPacedSessions / orders_per_sec;
  const auto deadline = Clock::now() + duration;
  std::atomic<bool> dropped{false};
  std::atomic<size_t> total_sent{0};

  const auto run_session = [&](int session) {
    auto next_send = Clock::now();
    size_t sent = 0;
    for (const Order &order : orders_by_session[session]) {
      if (dropped.load(std::memory_order_relaxed) || Clock::now() >= deadline)
        break;
      std::this_thread::sleep_until(next_send);
      next_send += interval;
      if (!connections[session].Send(&order, 1)) {
        dropped.store(true);
        break;
      }
      ++sent;
    }
    total_sent += sent;
  };

  std::vector<std::thread> sessions;
  for (int i = 0; i < kPacedSessions; ++i)
    sessions.emplace_back(run_session, i);
  for (std::thread &session : sessions)
    session.join();

  if (dropped.load())
    throw std::runtime_error("The engine hung up");
  return total_sent.load();
}

} // namespace

int main(int argc, char **argv) {
  std::signal(SIGPIPE, SIG_IGN);
  const std::string mode = argc > 4 ? argv[4] : "";
  const bool sequential = mode == "--sequential" && argc == 5;
  const bool paced = mode == "--paced" && argc == 7;
  if (!sequential && !paced) {
    std::cerr << "Usage: bot_replay <host> <port> <file.bin> "
                 "(--paced <orders_per_sec> <duration_ms> | --sequential)\n";
    return 2;
  }

  try {
    const std::string host = argv[1];
    const auto port = static_cast<uint16_t>(std::stoi(argv[2]));
    const std::vector<Order> orders = LoadOrders(argv[3]);
    const size_t sent = sequential
                            ? ReplaySequential(host, port, orders)
                            : ReplayPaced(host, port, orders, std::stoi(argv[5]),
                                          std::chrono::milliseconds(std::stoi(argv[6])));
    // Parsed by worker/load/replay.js.
    std::cout << "Orders sent: " << sent << "\n";
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
