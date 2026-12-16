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

constexpr uint32_t kSpinsPerCheck = 1024;
constexpr uint32_t kSpinsBeforeYield = 64 * 1024;
constexpr uint64_t kNoAnswer = ~0ULL;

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
  channel_->answers[0].id = kNoAnswer; // Request 0 is the engine saying it is ready.
  messages_.reserve(Channel::kSlots);
  return true;
}

void EngineClient::Send(Command command, uint32_t instrument, const Order &order) {
  ++last_id_;
  channel_->RequestSlot(last_id_).Write(last_id_, command, instrument, order, has_two_threads_);
}

EngineClient::Status EngineClient::TakeMessages(uint32_t thread, uint64_t count,
                                                MessageKind expected, size_t max_messages) {
  if (count > Channel::kSlots || messages_.size() + count > max_messages)
    return Status::ProtocolViolation;
  Channel::Lane &lane = channel_->lanes[thread];
  uint64_t &head = heads_[thread];
  for (const uint64_t end = head + count; head != end; ++head) {
    // A copy, because the engine can still change the slot.
    Message message;
    std::memcpy(&message, &lane.slots[head & Channel::kSlotMask], sizeof(message));
    if (message.kind != expected)
      return Status::ProtocolViolation;
    messages_.push_back(message);
  }
  lane.head.store(head, std::memory_order_release);
  return Status::Ok;
}

// A request with more messages than slots, such as a large book, can only finish
// if some are taken early. Messages of later requests are left alone.
EngineClient::Status EngineClient::TakeEarlyMessages(MessageKind expected, size_t max_messages) {
  for (uint32_t thread = 0; thread < Channel::kMaxThreads; ++thread) {
    const Channel::Lane &lane = channel_->lanes[thread];
    const uint64_t tail = lane.tail.load(std::memory_order_acquire);
    if (tail <= heads_[thread] || lane.full_request.load() != oldest_id_)
      continue;
    const Status status = TakeMessages(thread, tail - heads_[thread], expected, max_messages);
    if (status != Status::Ok)
      return status;
  }
  return Status::Ok;
}

// Spins until the oldest request is answered, and collects its messages. Most
// answers arrive within a few spins, so everything else is only done now and then.
EngineClient::Status EngineClient::Await(MessageKind expected, size_t max_messages,
                                         uint64_t timeout_ns) {
  messages_.clear();
  const Channel::Answer &answer = channel_->AnswerSlot(oldest_id_);
  uint64_t deadline = 0;

  for (uint32_t spins = 1; answer.id.load(std::memory_order_acquire) != oldest_id_; ++spins) {
    Channel::CpuRelax();
    if (spins % kSpinsPerCheck != 0)
      continue;

    const uint64_t now = MonotonicNowNs();
    if (deadline == 0)
      deadline = now + timeout_ns;
    if (now >= deadline)
      return Status::Timeout;
    const Status status = TakeEarlyMessages(expected, max_messages);
    if (status != Status::Ok)
      return status;
    if (spins >= kSpinsBeforeYield)
      sched_yield();
  }
  ++oldest_id_;

  // Read once: the engine can change them at any time.
  const uint32_t thread = answer.thread.load(std::memory_order_relaxed);
  const uint32_t count = answer.message_count.load(std::memory_order_relaxed);
  if (thread >= Channel::kMaxThreads || count < messages_.size())
    return Status::ProtocolViolation;
  const size_t remaining = count - messages_.size();
  return remaining == 0 ? Status::Ok
                        : TakeMessages(thread, remaining, expected, max_messages);
}

// The engine announces itself by answering request 0, which is never sent.
EngineClient::Status EngineClient::WaitReady(uint64_t timeout_ns) {
  const Status status = Await(MessageKind::Trade, 0, timeout_ns);
  // Not checked: an engine that lies about this only garbles its own orders.
  has_two_threads_ = channel_->engine_threads.load() > 1;
  return status;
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
  return Await(MessageKind::Trade, 0, timeout_ns);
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
