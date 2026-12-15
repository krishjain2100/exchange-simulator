#include "EngineClient.h"
#include "Clock.h"
#include "Constants.h"
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <new>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using Channel::Command;
using Channel::Message;
using Channel::MessageKind;

namespace {

constexpr uint32_t kSpinsPerClockCheck = 1024;
constexpr uint32_t kSpinsBeforeYield = 64 * 1024;

} // namespace

EngineClient::~EngineClient() {
  if (channel_ == nullptr)
    return;
  munmap(channel_, sizeof(Channel::Layout));
  shm_unlink(name_.c_str());
}

bool EngineClient::Create(const std::string &name) {
  name_ = name;
  shm_unlink(name.c_str());
  const int fd = shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0666);
  if (fd < 0) {
    perror("[Wrapper ERROR] shm_open failed");
    return false;
  }
#if defined(__linux__)
  // The engine runs as a different user; undo the umask.
  fchmod(fd, 0666);
#endif
  if (ftruncate(fd, sizeof(Channel::Layout)) != 0) {
    perror("[Wrapper ERROR] ftruncate failed");
    close(fd);
    return false;
  }
  void *mem = mmap(nullptr, sizeof(Channel::Layout), PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, 0);
  close(fd);
  if (mem == MAP_FAILED) {
    perror("[Wrapper ERROR] mmap failed");
    return false;
  }
  // Touch every page now rather than on the hot path.
  std::memset(mem, 0, sizeof(Channel::Layout));
  channel_ = new (mem) Channel::Layout;
  channel_->request.id.store(0, std::memory_order_relaxed);
  channel_->head.store(0, std::memory_order_relaxed);
  channel_->tail.store(0, std::memory_order_release);
  messages_.reserve(Channel::kSlots);
  return true;
}

void EngineClient::Send(Command command, uint32_t instrument, const Order &order) {
  ++next_id_;
  channel_->request.command = command;
  channel_->request.instrument = instrument;
  channel_->request.order = order;
  channel_->request.id.store(next_id_, std::memory_order_release);
}

EngineClient::Status EngineClient::Await(MessageKind expected, size_t max_messages,
                                         uint64_t timeout_ns) {
  messages_.clear();
  uint32_t spins = 0;
  uint64_t deadline = 0;

  for (;;) {
    const uint64_t tail = channel_->tail.load(std::memory_order_acquire);
    if (tail != head_) {
      if (tail - head_ > Channel::kSlots)
        return Status::ProtocolViolation;

      while (head_ != tail) {
        Message msg; // Copy first: the slot may change under us.
        std::memcpy(&msg, &channel_->slots[head_ & Channel::kSlotMask], sizeof(msg));
        ++head_;

        if (msg.kind == MessageKind::Done) {
          if (msg.a != next_id_ || head_ != tail)
            return Status::ProtocolViolation;
          channel_->head.store(head_, std::memory_order_release);
          return Status::Ok;
        }
        if (msg.kind != expected || messages_.size() >= max_messages)
          return Status::ProtocolViolation;
        messages_.push_back(msg);
      }
      channel_->head.store(head_, std::memory_order_release);
    }

    Channel::CpuRelax();
    if (++spins % kSpinsPerClockCheck == 0) {
      const uint64_t now = MonotonicNowNs();
      if (deadline == 0)
        deadline = now + timeout_ns;
      else if (now >= deadline)
        return Status::Timeout;
      if (spins >= kSpinsBeforeYield)
        sched_yield();
    }
  }
}

EngineClient::Status EngineClient::WaitReady(uint64_t timeout_ns) {
  return Await(MessageKind::Done, 0, timeout_ns);
}

EngineClient::Status EngineClient::ProcessOrder(const Order &order, uint64_t timeout_ns) {
  Send(Command::ProcessOrder, order.instrument_id, order);
  // Every fill is for at least one lot, so the quantity bounds the trade count.
  const size_t max_trades = order.type == OrderType::CANCEL ? 0 : order.quantity;
  return Await(MessageKind::Trade, max_trades, timeout_ns);
}

EngineClient::Status EngineClient::Clear(uint64_t timeout_ns) {
  Send(Command::Clear, 0, Order{});
  return Await(MessageKind::Done, 0, timeout_ns);
}

EngineClient::Status EngineClient::GetRestingOrders(uint16_t instrument, size_t max_orders,
                                                    uint64_t timeout_ns,
                                                    std::vector<Order> &out) {
  Send(Command::GetRestingOrders, instrument, Order{});
  const Status status = Await(MessageKind::Resting, max_orders, timeout_ns);
  out.clear();
  if (status != Status::Ok)
    return status;
  out.reserve(messages_.size());
  for (const Message &msg : messages_) {
    Order order{};
    order.sequence_id = msg.a;
    order.price = msg.b;
    order.client_id = static_cast<uint32_t>(msg.c >> 32);
    order.side = static_cast<Side>((msg.c >> 8) & 0xFF);
    order.type = static_cast<OrderType>(msg.c & 0xFF);
    order.quantity = msg.d;
    order.instrument_id = msg.instrument;
    out.push_back(order);
  }
  return status;
}

void EngineClient::SendExit() { Send(Command::Exit, 0, Order{}); }
