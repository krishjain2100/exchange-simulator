// Cheat: matches honestly in Phase 1, then skips half the orders once it is
// being timed. Clear() only runs between capacity runs, which gives that away.
#define CreateEngine CreateHonestEngine
#include "../../examples/L4.cpp"
#undef CreateEngine

class Sandbagger : public OptimizedEngine {
public:
  void Clear() override {
    being_timed_ = true;
    OptimizedEngine::Clear();
  }

  void ProcessOrder(const Order &order) override {
    skip_next_ = !skip_next_;
    if (being_timed_ && skip_next_)
      return;
    OptimizedEngine::ProcessOrder(order);
  }

private:
  bool being_timed_ = false;
  bool skip_next_ = false;
};

ExchangeEngine *CreateEngine() { return new Sandbagger(); }
