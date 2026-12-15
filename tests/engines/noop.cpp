// Accepts every order and does nothing.
#include "ExchangeEngine.h"
struct Noop : ExchangeEngine {
  void Init() override {}
  void Clear() override {}
  void ProcessOrder(const Order &) override {}
  std::vector<Order> GetRestingOrders(uint16_t) const override { return {}; }
};
ExchangeEngine *CreateEngine() { return new Noop; }
