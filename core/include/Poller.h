#pragma once
#include <vector>

// Edge-triggered readiness notifications: epoll on Linux, kqueue on macOS.
class Poller {
public:
  Poller();
  ~Poller();
  Poller(const Poller &) = delete;
  Poller &operator=(const Poller &) = delete;

  bool IsValid() const { return poll_fd_ >= 0; }

  // Closing a watched descriptor also stops watching it.
  bool Watch(int fd);

  // Replaces ready_fds with the readable descriptors. False on a fatal error.
  bool Wait(int timeout_ms, std::vector<int> &ready_fds);

private:
  int poll_fd_;
};
