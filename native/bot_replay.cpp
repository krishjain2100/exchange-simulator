// Phase 2 load: sends a recorded order file over one connection as fast as
// possible, so that every run delivers exactly the same sequence.
//
// Usage: bot_replay <host> <port> <file.bin>
#include "Order.h"
#include <arpa/inet.h>
#include <csignal>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <netinet/tcp.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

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

} // namespace

int main(int argc, char **argv) {
  std::signal(SIGPIPE, SIG_IGN);
  if (argc != 4) {
    std::cerr << "Usage: bot_replay <host> <port> <file.bin>\n";
    return 2;
  }

  try {
    const auto port = static_cast<uint16_t>(std::stoi(argv[2]));
    const std::vector<Order> orders = LoadOrders(argv[3]);
    if (!Connection(argv[1], port).Send(orders))
      throw std::runtime_error("The engine hung up");
    // Parsed by worker/phases/capacity.js.
    std::cout << "Orders sent: " << orders.size() << "\n";
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
