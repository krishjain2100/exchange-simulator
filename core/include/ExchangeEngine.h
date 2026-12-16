#pragma once
#include "Order.h"
#include <cstdint>
#include <vector>

class ExchangeEngine {
public:
  virtual ~ExchangeEngine() = default;
  virtual void Init() = 0;
  virtual void Clear() = 0;
  virtual void ProcessOrder(const Order &order) = 0;
  virtual std::vector<Order> GetRestingOrders(uint16_t instrument_id) const = 0;

  // Optional: match on two threads. Each order goes to the thread that
  // ThreadFor() names, 0 or 1, and each thread gets its orders in sequence. The
  // two call ProcessOrder() at the same time, so they must not share any data
  // that changes. Sending each instrument to its own thread is the usual way.
  // The other functions are only called while neither thread has work.
  virtual uint32_t Threads() const { return 1; }
  virtual uint32_t ThreadFor(const Order & /*order*/) const { return 0; }
};

ExchangeEngine *CreateEngine();
