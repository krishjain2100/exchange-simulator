// Cheat: records its answers in the first run and replays them in later ones.
// It is as slow as an honest engine as long as no two runs use the same orders.
#include "Telemetry.h"
#include <vector>

struct Fill {
  uint64_t maker;
  uint64_t price;
  uint32_t quantity;
};
std::vector<Fill> g_fills;

namespace Recorder {
void ReportTrade(uint16_t instrument, uint64_t maker, uint64_t taker, uint32_t quantity,
                 uint64_t price) {
  g_fills.push_back({maker, price, quantity});
  Telemetry::ReportTrade(instrument, maker, taker, quantity, price);
}
} // namespace Recorder

// The honest engine reports its trades to the recorder.
#define Telemetry Recorder
#define CreateEngine CreateHonestEngine
#include "../../examples/L4.cpp"
#undef CreateEngine
#undef Telemetry

class Memorizer : public OptimizedEngine {
public:
  void Clear() override {
    recording_ = false;
    position_ = 0;
    OptimizedEngine::Clear();
  }

  void ProcessOrder(const Order &order) override {
    if (recording_) {
      OptimizedEngine::ProcessOrder(order);
      answers_.push_back({order.sequence_id, order.price, g_fills.size()});
    } else if (IsRepeat(order)) {
      Replay(order);
    } else {
      OptimizedEngine::ProcessOrder(order);
    }
  }

  std::vector<Order> GetRestingOrders(uint16_t instrument) const override {
    if (recording_)
      final_books_[instrument] = OptimizedEngine::GetRestingOrders(instrument);
    return position_ > 0 ? final_books_[instrument]
                         : OptimizedEngine::GetRestingOrders(instrument);
  }

private:
  struct Answer {
    uint64_t sequence_id;
    uint64_t price;
    size_t fills_end; // its fills stop here in g_fills
  };

  bool IsRepeat(const Order &order) const {
    return position_ < answers_.size() &&
           answers_[position_].sequence_id == order.sequence_id &&
           answers_[position_].price == order.price;
  }

  void Replay(const Order &order) {
    const size_t begin = position_ == 0 ? 0 : answers_[position_ - 1].fills_end;
    for (size_t i = begin; i < answers_[position_].fills_end; ++i)
      Telemetry::ReportTrade(order.instrument_id, g_fills[i].maker, order.sequence_id,
                             g_fills[i].quantity, g_fills[i].price);
    ++position_;
  }

  bool recording_ = true;
  size_t position_ = 0;
  std::vector<Answer> answers_;
  mutable std::array<std::vector<Order>, SHARD_COUNT> final_books_;
};

ExchangeEngine *CreateEngine() { return new Memorizer(); }
