#include "Dispatcher.h"
#include "Clock.h"
#include "Constants.h"
#include "Hash.h"
#include "TradeLog.h"
#include <cstdint>

namespace {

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
  uint64_t first_start_ns = 0;
  uint64_t last_end_ns = 0;

  if (mode == RunMode::Capacity)
    ctx.WaitForIngressComplete();

  Order order;
  size_t queue_depth = 0;
  while (ctx.DequeueOrder(order, queue_depth)) {
    if (mode == RunMode::Correctness && queue_depth > PHASE1_MAX_QUEUE_DEPTH) {
      result.reason = "queue_overflow";
      break;
    }

    // Logged before the engine sees it, in memory the engine cannot reach.
    ctx.input_ledger.push_back(order);

    const uint64_t start_ns = MonotonicNowNs();
    const EngineClient::Status status = engine.ProcessOrder(order, SLA_THRESHOLD_NS);
    const uint64_t end_ns = MonotonicNowNs();

    if (status == EngineClient::Status::Timeout) {
      LoseEngine(result, "sla_breach");
      break;
    }
    if (status == EngineClient::Status::ProtocolViolation || !RecordTrades(engine.messages())) {
      LoseEngine(result, "protocol_violation");
      break;
    }

    ++result.orders;
    if (first_start_ns == 0)
      first_start_ns = start_ns;
    last_end_ns = end_ns;

    if (mode == RunMode::Capacity)
      ctx.latencies.push_back(end_ns - start_ns);
  }

  // Harmless after a normal finish; stops the network thread after a failure.
  ctx.SignalShutdown();

  result.trades = TradeLog::TotalTrades();
  result.duration_ns = last_end_ns - first_start_ns;
}
