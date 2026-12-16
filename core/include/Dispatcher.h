#pragma once
#include "EngineClient.h"
#include "Order.h"
#include "OrderQueue.h"
#include <cstdint>
#include <vector>

struct RunResult {
  const char *reason = "graceful";
  uint64_t orders = 0; // answered by the engine
  uint64_t trades = 0;
  uint64_t duration_ns = 0;        // capacity runs only
  std::vector<uint64_t> latencies; // capacity runs only, in nanoseconds
  std::vector<Order> order_log;    // every order, in the sequence it was sent

  // The engine stopped answering or broke the protocol; it can't be reused.
  bool engine_lost = false;
};

// Correctness: one order at a time, as the bots send them.
RunResult RunAsOrdersArrive(EngineClient &engine, OrderQueue &queue);

// Capacity: empties the engine's books, then times it on these orders.
RunResult RunFlatOut(EngineClient &engine, std::vector<Order> orders);
