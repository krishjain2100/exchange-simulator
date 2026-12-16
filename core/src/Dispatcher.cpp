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

// Reads the engine's answer to its oldest order. False if the engine is lost.
bool TakeAnswer(EngineClient &engine, RunResult &result) {
  const EngineClient::Status status = engine.AwaitOrder(SLA_THRESHOLD_NS);
  if (status == EngineClient::Status::Timeout) {
    LoseEngine(result, "sla_breach");
    return false;
  }
  if (status == EngineClient::Status::ProtocolViolation || !RecordTrades(engine.messages())) {
    LoseEngine(result, "protocol_violation");
    return false;
  }
  ++result.orders;
  return true;
}

// Phase 1: one order at a time, as they arrive.
void RunAsOrdersArrive(EngineClient &engine, RunContext &ctx, RunResult &result) {
  Order order;
  size_t queue_depth = 0;
  while (ctx.DequeueOrder(order, queue_depth)) {
    if (queue_depth > PHASE1_MAX_QUEUE_DEPTH) {
      result.reason = "queue_overflow";
      return;
    }
    // Logged before the engine sees it, in memory the engine cannot reach.
    ctx.input_ledger.push_back(order);
    engine.SendOrder(order);
    if (!TakeAnswer(engine, result))
      return;
  }
}

// Moves the whole load from the queue to the order log.
void LogWholeLoad(RunContext &ctx) {
  ctx.WaitForIngressComplete();
  Order order;
  size_t queue_depth = 0;
  while (ctx.DequeueOrder(order, queue_depth))
    ctx.input_ledger.push_back(order);
}

// Phase 2: the next orders are always waiting, so the engine never idles while
// the wrapper does its own work. An order's time runs from the previous answer
// to its own. Answering early gains nothing: the work left over still delays
// the next answer.
void RunFlatOut(EngineClient &engine, RunContext &ctx, RunResult &result) {
  LogWholeLoad(ctx);
  const std::vector<Order> &orders = ctx.input_ledger;
  size_t next = 0;
  const auto top_up = [&] {
    while (engine.Outstanding() < Channel::kMaxOutstanding && next < orders.size())
      engine.SendOrder(orders[next++]);
  };

  const uint64_t start_ns = MonotonicNowNs();
  const uint64_t start_ticks = CpuTicks();
  uint64_t previous_ticks = start_ticks;
  for (top_up(); engine.Outstanding() > 0; top_up()) {
    if (!TakeAnswer(engine, result))
      break;
    const uint64_t now_ticks = CpuTicks();
    ctx.latencies.push_back(now_ticks - previous_ticks);
    previous_ticks = now_ticks;
  }
  result.duration_ns = MonotonicNowNs() - start_ns;

  if (previous_ticks == start_ticks)
    return;
  const double ns_per_tick = static_cast<double>(result.duration_ns) /
                             static_cast<double>(previous_ticks - start_ticks);
  for (uint64_t &latency : ctx.latencies)
    latency = static_cast<uint64_t>(static_cast<double>(latency) * ns_per_tick);
}

} // namespace

void RunDispatcher(EngineClient &engine, RunContext &ctx, RunResult &result) {
  if (ctx.Mode() == RunMode::Capacity)
    RunFlatOut(engine, ctx, result);
  else
    RunAsOrdersArrive(engine, ctx, result);

  // Harmless after a normal finish; stops the network thread after a failure.
  ctx.SignalShutdown();
  result.trades = TradeLog::TotalTrades();
}
