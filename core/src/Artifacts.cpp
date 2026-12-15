#include "Artifacts.h"
#include "Constants.h"
#include "Hash.h"
#include "TradeLog.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

struct Percentiles {
  uint64_t p50 = 0, p90 = 0, p99 = 0;
};

Percentiles Summarize(std::vector<uint64_t> &samples) {
  if (samples.empty())
    return {};
  const auto at = [&](double q) {
    const size_t idx =
        std::min(samples.size() - 1,
                 static_cast<size_t>(q * static_cast<double>(samples.size())));
    std::nth_element(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(idx),
                     samples.end());
    return samples[idx];
  };
  return {at(0.50), at(0.90), at(0.99)};
}

template <typename T> bool WriteAll(FILE *file, const T *data, size_t count) {
  return count == 0 || fwrite(data, sizeof(T), count, file) == count;
}

} // namespace

namespace Artifacts {

bool WriteMetrics(const std::string &path, const RunResult &result, RunContext &ctx) {
  const Percentiles engine = Summarize(ctx.latencies);
  const Percentiles ack = Summarize(ctx.ack_latencies);

  std::ofstream file(path);
  file << result.orders << "," << result.trades << "," << result.duration_ns << ","
       << result.max_ops << "," << result.reason << "," << engine.p50 << ","
       << engine.p90 << "," << engine.p99 << "," << ack.p50 << "," << ack.p90 << ","
       << ack.p99 << "\n";
  file.close();

  std::cout << "[Wrapper] orders: " << result.orders << " | trades: " << result.trades
            << " | max_ops: " << result.max_ops << " | reason: " << result.reason
            << " | engine p50/p99: " << engine.p50 << "/" << engine.p99
            << " ns | ack p50/p99: " << ack.p50 << "/" << ack.p99 << " ns\n";
  return file.good();
}

bool WriteVerification(EngineClient &engine, RunContext &ctx, RunResult &result) {
  FILE *payload = fopen("payload.bin", "wb");
  if (payload == nullptr)
    return false;

  bool ok = true;
  for (uint16_t i = 1; ok && i <= NUM_INSTRUMENTS; ++i) {
    std::vector<Order> resting;
    const auto status = engine.GetRestingOrders(i, ctx.input_ledger.size(),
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
  ok = WriteAll(ledger, ctx.input_ledger.data(), ctx.input_ledger.size()) && ok;
  return fclose(ledger) == 0 && ok;
}

} // namespace Artifacts
