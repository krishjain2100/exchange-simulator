#include "Dispatcher.h"
#include "Clock.h"
#include "Constants.h"
#include "Hash.h"
#include "TradeLog.h"
#include <cstdint>
#include <utility>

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

// Converts the latencies from CPU ticks to nanoseconds.
void ScaleToNanoseconds(std::vector<uint64_t> &latencies, uint64_t run_ticks, uint64_t run_ns) {
  if (run_ticks == 0)
    return;
  const double ns_per_tick = static_cast<double>(run_ns) / static_cast<double>(run_ticks);
  for (uint64_t &latency : latencies)
    latency = static_cast<uint64_t>(static_cast<double>(latency) * ns_per_tick);
}

} // namespace

RunResult RunAsOrdersArrive(EngineClient &engine, OrderQueue &queue) {
  RunResult result;
  result.order_log.reserve(RESERVED_ORDERS);
  Order order;
  size_t queue_depth = 0;
  while (queue.Pop(order, queue_depth)) {
    if (queue_depth > MAX_QUEUE_DEPTH) {
      result.reason = "queue_overflow";
      break;
    }
    // Logged before the engine sees it, in memory the engine cannot reach.
    result.order_log.push_back(order);
    engine.SendOrder(order);
    if (!TakeAnswer(engine, result))
      break;
  }
  result.trades = TradeLog::TotalTrades();
  return result;
}

// The next orders are always waiting, so the engine never idles while the
// wrapper does its own work. An order's time runs from the previous answer to
// its own. Answering early gains nothing: the work left over still delays the
// next answer.
RunResult RunFlatOut(EngineClient &engine, std::vector<Order> orders) {
  RunResult result;
  result.order_log = std::move(orders);
  const std::vector<Order> &log = result.order_log;
  // Filled with zeros first, so that the memory is ready before the clock starts.
  result.latencies.resize(log.size());

  TradeLog::Reset();
  if (engine.Clear(CONTROL_TIMEOUT_NS) != EngineClient::Status::Ok) {
    LoseEngine(result, "clear_failed");
    return result;
  }

  size_t next = 0;
  const auto top_up = [&] {
    while (engine.Outstanding() < Channel::kMaxOutstanding && next < log.size())
      engine.SendOrder(log[next++]);
  };

  const uint64_t start_ns = MonotonicNowNs();
  const uint64_t start_ticks = CpuTicks();
  uint64_t previous_ticks = start_ticks;
  for (top_up(); engine.Outstanding() > 0; top_up()) {
    if (!TakeAnswer(engine, result))
      break;
    const uint64_t now_ticks = CpuTicks();
    result.latencies[result.orders - 1] = now_ticks - previous_ticks;
    previous_ticks = now_ticks;
  }
  result.duration_ns = MonotonicNowNs() - start_ns;

  result.latencies.resize(result.orders);
  ScaleToNanoseconds(result.latencies, previous_ticks - start_ticks, result.duration_ns);
  result.trades = TradeLog::TotalTrades();
  return result;
}
