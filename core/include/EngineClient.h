#pragma once
#include "Channel.h"
#include "Order.h"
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

  // Trades reported for this order are left in messages().
  Status ProcessOrder(const Order &order, uint64_t timeout_ns);
  Status Clear(uint64_t timeout_ns);
  Status GetRestingOrders(uint16_t instrument, size_t max_orders, uint64_t timeout_ns,
                          std::vector<Order> &out);
  void SendExit();

  const std::vector<Channel::Message> &messages() const { return messages_; }

private:
  void Send(Channel::Command command, uint32_t instrument, const Order &order);
  Status Await(Channel::MessageKind expected, size_t max_messages, uint64_t timeout_ns);

  Channel::Layout *channel_ = nullptr;
  std::string name_;
  // Private copies: the values in shared memory are never trusted.
  uint64_t next_id_ = 0;
  uint64_t head_ = 0;
  std::vector<Channel::Message> messages_;
};
