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
  // Zeroing also touches every page now rather than on the hot path.
  channel_ = new (mem) Channel::Layout{};
  messages_.reserve(Channel::kSlots);
  return true;
}

void EngineClient::Send(Command command, uint32_t instrument, const Order &order) {
  ++last_id_;
  Channel::Request &request = channel_->RequestSlot(last_id_);
  request.command = command;
  request.instrument = instrument;
  request.order = order;
  request.id.store(last_id_, std::memory_order_release);
}

// Spins until the engine has published something. `deadline` starts at 0 and is
// set on the first clock check, which keeps the clock out of the fast path.
bool EngineClient::WaitForMessage(uint64_t &deadline, uint64_t timeout_ns) {
  if (head_ != tail_)
    return true;

  channel_->head.store(head_, std::memory_order_release);
  for (uint32_t spins = 1;; ++spins) {
    tail_ = channel_->tail.load(std::memory_order_acquire);
    if (head_ != tail_)
      return true;

    Channel::CpuRelax();
    if (spins % kSpinsPerClockCheck != 0)
      continue;
    const uint64_t now = MonotonicNowNs();
    if (deadline == 0)
      deadline = now + timeout_ns;
    if (now >= deadline)
      return false;
    if (spins >= kSpinsBeforeYield)
      sched_yield();
  }
}

Message EngineClient::TakeMessage() {
  // A copy, because the engine can still change the slot.
  Message message;
  std::memcpy(&message, &channel_->slots[head_ & Channel::kSlotMask], sizeof(message));
  ++head_;
  return message;
}

// Collects the messages that answer the oldest request, up to its DONE.
EngineClient::Status EngineClient::Await(MessageKind expected, size_t max_messages,
                                         uint64_t timeout_ns) {
  messages_.clear();
  uint64_t deadline = 0;

  for (;;) {
    if (!WaitForMessage(deadline, timeout_ns))
      return Status::Timeout;
    if (tail_ - head_ > Channel::kSlots)
      return Status::ProtocolViolation;

    const Message message = TakeMessage();
    if (message.kind == MessageKind::Done) {
      const bool answers_oldest = message.a == oldest_id_;
      ++oldest_id_;
      return answers_oldest ? Status::Ok : Status::ProtocolViolation;
    }
    if (message.kind != expected || messages_.size() >= max_messages)
      return Status::ProtocolViolation;
    messages_.push_back(message);
  }
}

// The engine announces itself by answering request 0, which is never sent.
EngineClient::Status EngineClient::WaitReady(uint64_t timeout_ns) {
  return Await(MessageKind::Done, 0, timeout_ns);
}

void EngineClient::SendOrder(const Order &order) {
  Send(Command::ProcessOrder, order.instrument_id, order);
  // Every fill is for at least one lot, so the quantity bounds the trade count.
  MaxTrades(last_id_) = order.type == OrderType::CANCEL ? 0 : order.quantity;
}

EngineClient::Status EngineClient::AwaitOrder(uint64_t timeout_ns) {
  return Await(MessageKind::Trade, MaxTrades(oldest_id_), timeout_ns);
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
