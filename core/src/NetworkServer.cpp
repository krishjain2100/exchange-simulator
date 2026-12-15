#include "NetworkServer.h"
#include "Clock.h"
#include "OrderParser.h"
#include "Poller.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace {

constexpr int kDefaultPort = 8080;
constexpr int kListenBacklog = 4096;
constexpr int kPollTimeoutMs = 100;
constexpr size_t kReceiveBytes = 16 * 1024;
// After the poison pill, how long a silent connection may hold up the end.
constexpr uint64_t kDrainGraceNs = 2 * kNanosPerSecond;

int PortFromEnv() {
  const char *port = std::getenv("HFT_PORT");
  return port != nullptr ? std::atoi(port) : kDefaultPort;
}

bool SetNonBlocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

int OpenListeningSocket(int port) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;

  const int enabled = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled));

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = INADDR_ANY;
  address.sin_port = htons(static_cast<uint16_t>(port));

  const bool ready =
      bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0 &&
      listen(fd, kListenBacklog) == 0 && SetNonBlocking(fd);
  if (!ready) {
    close(fd);
    return -1;
  }
  return fd;
}

// Reads orders from every connected bot and puts them on the dispatcher queue.
class OrderServer {
public:
  OrderServer(int listen_fd, RunContext &ctx) : listen_fd_(listen_fd), ctx_(ctx) {}

  ~OrderServer() {
    for (const auto &[fd, pending] : clients_)
      close(fd);
  }

  void Run() {
    if (!poller_.IsValid() || !poller_.Watch(listen_fd_)) {
      perror("[Wrapper ERROR] Could not watch the listening socket");
      return;
    }

    std::vector<int> ready_fds;
    while (!ctx_.IngressClosed() && !IsDrained()) {
      if (!poller_.Wait(kPollTimeoutMs, ready_fds)) {
        perror("[Wrapper ERROR] Polling failed");
        return;
      }
      for (const int fd : ready_fds) {
        if (fd == listen_fd_)
          AcceptClients();
        else
          ReadFrom(fd);
      }
    }
  }

private:
  void AcceptClients() {
    for (;;) {
      const int fd = accept(listen_fd_, nullptr, nullptr);
      if (fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK)
          perror("[Wrapper ERROR] Accept failed");
        return;
      }
      if (!SetNonBlocking(fd) || !poller_.Watch(fd)) {
        close(fd);
        continue;
      }
      clients_[fd].reserve(kReceiveBytes);
    }
  }

  // Notifications are edge-triggered, so read until the socket is empty.
  void ReadFrom(int fd) {
    const auto client = clients_.find(fd);
    if (client == clients_.end())
      return;

    std::vector<char> &pending = client->second;
    char chunk[kReceiveBytes];
    while (!ctx_.IngressClosed()) {
      const ssize_t received = recv(fd, chunk, sizeof(chunk), 0);
      if (received > 0) {
        pending.insert(pending.end(), chunk, chunk + received);
        HandleCompleteFrames(pending);
        continue;
      }

      const bool nothing_more_yet =
          received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
      if (!nothing_more_yet) {
        clients_.erase(client);
        close(fd);
      }
      return;
    }
  }

  // Consumes whole frames and leaves a partial one for the next read.
  void HandleCompleteFrames(std::vector<char> &pending) {
    const uint64_t received_at_ns = MonotonicNowNs();
    last_data_ns_ = received_at_ns;
    size_t offset = 0;
    for (; pending.size() - offset >= sizeof(Order); offset += sizeof(Order))
      HandleFrame(pending.data() + offset, received_at_ns);
    pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(offset));
  }

  void HandleFrame(const char *frame, uint64_t received_at_ns) {
    const ParsedMessage message = ParseOrderFrame(frame, sizeof(Order));
    switch (message.kind) {
    case ParsedMessage::Kind::Order:
      ctx_.EnqueueOrder(message.order, received_at_ns);
      break;
    case ParsedMessage::Kind::PoisonPill:
      HandlePoisonPill(message.order.sequence_id);
      break;
    case ParsedMessage::Kind::Invalid:
      break;
    }
  }

  void HandlePoisonPill(uint64_t probe_id) {
    if (probe_id != ctx_.ProbeId()) {
      std::cout << "[Wrapper] Ignored stale poison pill for probe " << probe_id << "\n";
      return;
    }
    std::cout << "[Wrapper] Load complete for probe " << probe_id << "\n";
    draining_ = true;
  }

  // The pill can overtake orders still in flight on other connections, so wait
  // for every client to hang up before ending the probe.
  bool IsDrained() const {
    return draining_ &&
           (clients_.empty() || MonotonicNowNs() - last_data_ns_ >= kDrainGraceNs);
  }

  int listen_fd_;
  RunContext &ctx_;
  Poller poller_;
  std::unordered_map<int, std::vector<char>> clients_; // fd -> unparsed bytes
  bool draining_ = false;
  uint64_t last_data_ns_ = 0;
};

} // namespace

void RunNetworkServer(RunContext &ctx) {
  const int port = PortFromEnv();
  const int listen_fd = OpenListeningSocket(port);
  if (listen_fd < 0) {
    perror("[Wrapper ERROR] Could not open the order port");
    std::_Exit(1);
  }

  // The worker waits for this line before sending load.
  std::cout << "[Wrapper] Probe " << ctx.ProbeId() << " listening on port " << port << "\n";
  OrderServer(listen_fd, ctx).Run();

  close(listen_fd);
  ctx.SignalIngressComplete();
}
