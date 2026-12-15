#include "TradeLog.h"
#include "Constants.h"
#include <array>

namespace {
std::array<std::vector<uint64_t>, SHARD_COUNT> g_hashes;
} // namespace

namespace TradeLog {

void Append(uint16_t instrument_id, uint64_t hash) {
  g_hashes[instrument_id].push_back(hash);
}

const std::vector<uint64_t> &Hashes(uint16_t instrument_id) {
  return g_hashes[instrument_id];
}

uint64_t TotalTrades() {
  uint64_t total = 0;
  for (const auto &ledger : g_hashes)
    total += ledger.size();
  return total;
}

void Reserve(size_t per_instrument) {
  for (auto &ledger : g_hashes)
    ledger.reserve(per_instrument);
}

void Reset() {
  for (auto &ledger : g_hashes)
    ledger.clear();
}

} // namespace TradeLog
