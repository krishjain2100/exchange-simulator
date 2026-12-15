#pragma once
#include <cstddef>
#include <cstdint>

constexpr int NUM_INSTRUMENTS = 4;
constexpr int SHARD_COUNT = NUM_INSTRUMENTS + 1;

// HFT_RUN_MODE values. Only the trusted wrapper sees this variable.
constexpr const char *RUN_MODE_CORRECTNESS = "correctness";
constexpr const char *RUN_MODE_CAPACITY = "capacity";

// An engine that takes longer than this on one order has failed the run.
constexpr uint64_t SLA_THRESHOLD_NS = 1'000'000'000;

// Init(), Clear() and GetRestingOrders() are allowed to be slow.
constexpr uint64_t CONTROL_TIMEOUT_NS = 60'000'000'000;

// Ring buffer capacity. Must hold the whole capacity file.
constexpr size_t ORDER_QUEUE_CAPACITY = 1 << 23; // 8,388,608

// Circuit-breaker backlog limit (correctness mode only).
constexpr size_t PHASE1_MAX_QUEUE_DEPTH = 2'000'000;

// Memory set aside for the order log and latency samples. Both phases send
// fewer orders than this.
constexpr size_t RESERVED_ORDERS = 4'000'000;
