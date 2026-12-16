// An honest engine that matches on two threads: one L4 engine for the odd
// instruments and one for the even.
#define CreateEngine CreateHalf
#include "../../examples/L4.cpp"
#undef CreateEngine
#include <memory>

class TwoThreadEngine : public ExchangeEngine {
public:
  uint32_t Threads() const override { return 2; }
  uint32_t ThreadFor(const Order &order) const override { return order.instrument_id % 2; }

  void Init() override {
    for (const auto &half : halves_)
      half->Init();
  }
  void Clear() override {
    for (const auto &half : halves_)
      half->Clear();
  }
  void ProcessOrder(const Order &order) override {
    halves_[order.instrument_id % 2]->ProcessOrder(order);
  }
  std::vector<Order> GetRestingOrders(uint16_t instrument) const override {
    return halves_[instrument % 2]->GetRestingOrders(instrument);
  }

private:
  std::unique_ptr<ExchangeEngine> halves_[2]{std::unique_ptr<ExchangeEngine>(CreateHalf()),
                                             std::unique_ptr<ExchangeEngine>(CreateHalf())};
};

ExchangeEngine *CreateEngine() { return new TwoThreadEngine(); }
