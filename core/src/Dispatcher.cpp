#include "Dispatcher.h"
#include "Clock.h"
#include "Constants.h"
#include "Hash.h"
#include "TradeLog.h"
#include <algorithm>
#include <cstdint>
#include <iostream>

namespace {

// Highest order rate over a full second. Partial seconds are ignored because a
// short tail would inflate the rate.
class PeakRate {
public:
  void OnOrder(uint64_t now_ns) {
    if (window_start_ns_ == 0)
      window_start_ns_ = now_ns;
    ++orders_in_window_;

    const uint64_t elapsed = now_ns - window_start_ns_;
    if (elapsed >= kNanosPerSecond) {
      peak_ = std::max<uint64_t>(peak_, orders_in_window_ * kNanosPerSecond / elapsed);
      window_start_ns_ = now_ns;
      orders_in_window_ = 0;
    }
  }
  uint64_t Get() const { return peak_; }

private:
  uint64_t window_start_ns_ = 0;
  uint64_t orders_in_window_ = 0;
  uint64_t peak_ = 0;
};

// Samples the run at intervals and trips after several bad samples in a row,
// so that a single hiccup does not fail an engine.
class HealthMonitor {
public:
  explicit HealthMonitor(const RunContext &ctx) : ctx_(ctx) {}

  // Returns why the engine is unhealthy, or nullptr.
  const char *Check(uint64_t order_count, size_t queue_depth, uint64_t latency_ns) {
    if (order_count % HEALTH_CHECK_INTERVAL != 0)
      return nullptr;

    const bool is_behind = queue_depth > ctx_.BreachQueueDepth();
    const bool is_slow = latency_ns > ctx_.BreachProcessNs();
    if (!is_behind && !is_slow) {
      bad_samples_ = 0;
      return nullptr;
    }
    if (++bad_samples_ < ctx_.BreachDebounce())
      return nullptr;

    if (is_behind && is_slow)
      return "health_breach_queue_depth_and_latency";
    return is_behind ? "health_breach_queue_depth" : "health_breach_latency";
  }

private:
  const RunContext &ctx_;
  uint32_t bad_samples_ = 0;
};

// False if the engine reported a fill on an instrument that does not exist.
bool RecordTrades(const std::vector<Channel::Message> &trades) {
  for (const Channel::Message &trade : trades) {
    if (trade.instrument < 1 || trade.instrument > NUM_INSTRUMENTS)
      return false;
    TradeLog::Append(trade.instrument,
                     HashTrade(trade.instrument, trade.a, trade.b, trade.d, trade.c));
  }
  return true;
}

void LoseEngine(RunResult &result, const char *reason) {
  result.engine_lost = true;
  result.reason = reason;
}

} // namespace

void RunDispatcher(EngineClient &engine, RunContext &ctx, RunResult &result) {
  const RunMode mode = ctx.Mode();
  HealthMonitor health(ctx);
  PeakRate peak_rate;
  uint64_t first_start_ns = 0;
  uint64_t last_end_ns = 0;

  if (mode == RunMode::Capacity)
    ctx.WaitForIngressComplete();

  QueuedOrder queued;
  size_t queue_depth = 0;
  while (ctx.DequeueOrder(queued, queue_depth)) {
    if (mode == RunMode::Correctness && queue_depth > PHASE1_MAX_QUEUE_DEPTH) {
      result.reason = "queue_overflow";
      break;
    }

    // Logged before the engine sees it, in memory the engine cannot reach.
    ctx.input_ledger.push_back(queued.order);

    const uint64_t start_ns = MonotonicNowNs();
    const EngineClient::Status status = engine.ProcessOrder(queued.order, SLA_THRESHOLD_NS);
    const uint64_t end_ns = MonotonicNowNs();
    const uint64_t latency_ns = end_ns - start_ns;

    if (status == EngineClient::Status::Timeout) {
      LoseEngine(result, "sla_breach");
      break;
    }
    if (status == EngineClient::Status::ProtocolViolation || !RecordTrades(engine.messages())) {
      LoseEngine(result, "protocol_violation");
      break;
    }

    ++result.orders;
    peak_rate.OnOrder(end_ns);
    if (first_start_ns == 0)
      first_start_ns = start_ns;
    last_end_ns = end_ns;

    if (mode == RunMode::Correctness)
      continue;

    ctx.latencies.push_back(latency_ns);
    ctx.ack_latencies.push_back(end_ns - queued.ingress_ns);

    if (mode == RunMode::Benchmark) {
      if (const char *problem = health.Check(result.orders, queue_depth, latency_ns)) {
        result.reason = problem;
        break;
      }
    }
  }

  // Harmless after a normal finish; stops the network thread after a failure.
  ctx.SignalShutdown();

  result.trades = TradeLog::TotalTrades();
  result.duration_ns = last_end_ns - first_start_ns;
  result.max_ops = peak_rate.Get();
}
