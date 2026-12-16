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
  std::vector<Order> order_log;    // every order, in the sequence it was sent

  // Capacity runs only: each order's latency, in steps of the CPU's time counter.
  std::vector<uint64_t> latency_ticks;
  double ns_per_tick = 0;

  // The engine stopped answering or broke the protocol; it can't be reused.
  bool engine_lost = false;
};

// Correctness: one order at a time, as the bots send them.
RunResult RunAsOrdersArrive(EngineClient &engine, OrderQueue &queue);

// Capacity: empties the engine's books, then times it on these orders.
RunResult RunFlatOut(EngineClient &engine, std::vector<Order> orders);
