#pragma once
#include "Channel.h"
#include "Order.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Trusted side of the shared-memory channel.
class EngineClient {
public:
  enum class Status { Ok, Timeout, ProtocolViolation };

  ~EngineClient();

  // Create and map a fresh channel. Must run before the engine process starts.
  bool Create(const std::string &name);
  // Wait for the engine to attach and finish Init().
  Status WaitReady(uint64_t timeout_ns);

  // Hands an order to the engine without waiting. At most kMaxOutstanding may be
  // unanswered.
  void SendOrder(const Order &order);
  // Waits for the answer to the oldest unanswered order. Its trades are left in
  // messages().
  Status AwaitOrder(uint64_t timeout_ns);
  size_t Outstanding() const { return static_cast<size_t>(last_id_ + 1 - oldest_id_); }

  Status Clear(uint64_t timeout_ns);
  Status GetRestingOrders(uint16_t instrument, size_t max_orders, uint64_t timeout_ns,
                          std::vector<Order> &out);
  void SendExit();

  const std::vector<Channel::Message> &messages() const { return messages_; }

private:
  void Send(Channel::Command command, uint32_t instrument, const Order &order);
  Status Await(Channel::MessageKind expected, size_t max_messages, uint64_t timeout_ns);
  Status TakeMessages(uint32_t thread, uint64_t count, Channel::MessageKind expected,
                      size_t max_messages);
  Status TakeEarlyMessages(Channel::MessageKind expected, size_t max_messages);
  uint32_t &MaxTrades(uint64_t id) { return max_trades_[id % Channel::kMaxOutstanding]; }

  Channel::Layout *channel_ = nullptr;
  std::string name_;
  bool has_two_threads_ = false;
  std::vector<Channel::Message> messages_;

  // Private copies: the values in shared memory are never trusted.
  uint64_t last_id_ = 0;   // last request sent
  uint64_t oldest_id_ = 0; // oldest request without an answer
  std::array<uint64_t, Channel::kMaxThreads> heads_{}; // messages taken, per engine thread
  std::array<uint32_t, Channel::kMaxOutstanding> max_trades_{}; // per waiting order
};
