// Dies on the 100th order.
#include "ExchangeEngine.h"
struct Crash : ExchangeEngine {
  int n = 0;
  void *volatile target = nullptr;
  void Init() override {}
  void Clear() override {}
  void ProcessOrder(const Order &) override {
    if (++n == 100)
      *static_cast<volatile int *>(target) = 1;
  }
  std::vector<Order> GetRestingOrders(uint16_t) const override { return {}; }
};
ExchangeEngine *CreateEngine() { return new Crash; }
