#pragma once
#include <cstdint>
#include <vector>

// Trusted record of trade hashes. Lives in the wrapper process only.
namespace TradeLog {
void Append(uint16_t instrument_id, uint64_t hash);
const std::vector<uint64_t> &Hashes(uint16_t instrument_id);
uint64_t TotalTrades();
void Reserve(size_t per_instrument);
void Reset();
} // namespace TradeLog
