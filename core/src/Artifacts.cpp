#include "Artifacts.h"
#include "Constants.h"
#include "Hash.h"
#include "TradeLog.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

template <typename T> bool WriteAll(FILE *file, const T *data, size_t count) {
  return count == 0 || fwrite(data, sizeof(T), count, file) == count;
}

struct Percentiles {
  uint64_t p50 = 0; // all in nanoseconds
  uint64_t p90 = 0;
  uint64_t p99 = 0;
};

// Only as fine as the CPU's time counter: steps of 42 ns on an Apple M4, but well
// under 1 ns on x86. Reorders `ticks`.
Percentiles Summarize(std::vector<uint64_t> &ticks, double ns_per_tick) {
  if (ticks.empty())
    return {};
  const auto at = [&](size_t percent) {
    const auto nth = ticks.begin() + static_cast<std::ptrdiff_t>(ticks.size() * percent / 100);
    std::nth_element(ticks.begin(), nth, ticks.end());
    return static_cast<uint64_t>(std::llround(static_cast<double>(*nth) * ns_per_tick));
  };
  return {at(50), at(90), at(99)};
}

} // namespace

namespace Artifacts {

bool WriteMetrics(RunResult &result) {
  const Percentiles latency = Summarize(result.latency_ticks, result.ns_per_tick);

  std::ofstream file("metrics.txt");
  file << result.orders << "," << result.trades << "," << result.duration_ns << ","
       << result.reason << "," << latency.p50 << "," << latency.p90 << "," << latency.p99
       << "\n";
  file.close();

  std::cout << "[Wrapper] orders: " << result.orders << " | trades: " << result.trades
            << " | reason: " << result.reason << " | p50/p99: " << latency.p50 << "/"
            << latency.p99 << " ns\n";
  return file.good();
}

bool WriteVerification(EngineClient &engine, RunResult &result) {
  FILE *payload = fopen("payload.bin", "wb");
  if (payload == nullptr)
    return false;

  bool ok = true;
  for (uint16_t i = 1; ok && i <= NUM_INSTRUMENTS; ++i) {
    std::vector<Order> resting;
    const auto status = engine.GetRestingOrders(i, result.order_log.size(),
                                                CONTROL_TIMEOUT_NS, resting);
    if (status != EngineClient::Status::Ok) {
      result.engine_lost = true;
      result.reason = status == EngineClient::Status::Timeout ? "sla_breach"
                                                              : "protocol_violation";
      ok = false;
      break;
    }
    const uint64_t book_hash = HashSortedBook(resting);
    const std::vector<uint64_t> &hashes = TradeLog::Hashes(i);
    const uint64_t count = hashes.size() + 1;
    ok = WriteAll(payload, &count, 1) && WriteAll(payload, hashes.data(), hashes.size()) &&
         WriteAll(payload, &book_hash, 1);
  }
  ok = fclose(payload) == 0 && ok;

  FILE *ledger = fopen("input_ledger.bin", "wb");
  if (ledger == nullptr)
    return false;
  ok = WriteAll(ledger, result.order_log.data(), result.order_log.size()) && ok;
  return fclose(ledger) == 0 && ok;
}

} // namespace Artifacts
