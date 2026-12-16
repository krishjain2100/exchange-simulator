// An honest engine that looks ahead: L4, but it loads the order that a coming
// cancel will remove, so that it is already in the cache when its turn comes.
#include "Constants.h"
#include "ExchangeEngine.h"
#include "LookAhead.h"
#include "Telemetry.h"
#include <array>
#include <iostream>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Opens up L4's private members.
#define class struct
#define CreateEngine CreateL4
#include "../../examples/L4.cpp"
#undef CreateEngine
#undef class

class LookAheadEngine : public OptimizedEngine {
public:
  void ProcessOrder(const Order &order) override {
    // Far enough ahead for the data to arrive from memory in time.
    constexpr size_t kDistance = 8;
    Order coming;
    if (LookAhead::Peek(kDistance, coming) && coming.type == OrderType::CANCEL) {
      const auto target = order_index_.find(coming.price);
      if (target != order_index_.end())
        __builtin_prefetch(&pool_[target->second.node], 1);
    }
    OptimizedEngine::ProcessOrder(order);
  }
};

ExchangeEngine *CreateEngine() { return new LookAheadEngine(); }
