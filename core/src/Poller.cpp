#include "Poller.h"
#include <cerrno>
#include <unistd.h>

#if defined(__linux__)
#include <sys/epoll.h>
#elif defined(__APPLE__)
#include <sys/event.h>
#else
#error "Poller requires Linux (epoll) or macOS (kqueue)"
#endif

namespace {
constexpr int kMaxEvents = 256;
} // namespace

Poller::~Poller() {
  if (IsValid())
    close(poll_fd_);
}

#if defined(__linux__)

Poller::Poller() : poll_fd_(epoll_create1(0)) {}

bool Poller::Watch(int fd) {
  epoll_event event{};
  event.events = EPOLLIN | EPOLLET | EPOLLRDHUP;
  event.data.fd = fd;
  return epoll_ctl(poll_fd_, EPOLL_CTL_ADD, fd, &event) == 0;
}

bool Poller::Wait(int timeout_ms, std::vector<int> &ready_fds) {
  ready_fds.clear();
  epoll_event events[kMaxEvents];
  const int count = epoll_wait(poll_fd_, events, kMaxEvents, timeout_ms);
  if (count < 0)
    return errno == EINTR;
  for (int i = 0; i < count; ++i)
    ready_fds.push_back(events[i].data.fd);
  return true;
}

#elif defined(__APPLE__)

Poller::Poller() : poll_fd_(kqueue()) {}

bool Poller::Watch(int fd) {
  struct kevent event{};
  EV_SET(&event, fd, EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, nullptr);
  return kevent(poll_fd_, &event, 1, nullptr, 0, nullptr) == 0;
}

bool Poller::Wait(int timeout_ms, std::vector<int> &ready_fds) {
  ready_fds.clear();
  struct kevent events[kMaxEvents];
  const timespec timeout{timeout_ms / 1000, (timeout_ms % 1000) * 1'000'000L};
  const int count = kevent(poll_fd_, nullptr, 0, events, kMaxEvents, &timeout);
  if (count < 0)
    return errno == EINTR;
  for (int i = 0; i < count; ++i)
    ready_fds.push_back(static_cast<int>(events[i].ident));
  return true;
}

#endif
