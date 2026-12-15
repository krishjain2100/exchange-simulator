#pragma once
#include <cstddef>
#include <cstdint>

constexpr int NUM_INSTRUMENTS = 4;
constexpr int SHARD_COUNT = NUM_INSTRUMENTS + 1;

// HFT_RUN_MODE values. Only the trusted wrapper sees this variable.
constexpr const char *RUN_MODE_CORRECTNESS = "correctness";
constexpr const char *RUN_MODE_CAPACITY = "capacity";
constexpr const char *RUN_MODE_BENCHMARK = "benchmark";

// An engine that takes longer than this on one order has failed the run.
constexpr uint64_t SLA_THRESHOLD_NS = 1'000'000'000;

// Init(), Clear() and GetRestingOrders() are allowed to be slow.
constexpr uint64_t CONTROL_TIMEOUT_NS = 60'000'000'000;

// Ring buffer capacity (compile-time). Must exceed both phase thresholds.
constexpr size_t ORDER_QUEUE_CAPACITY = 1 << 23; // 8,388,608

// Circuit-breaker backlog limit (correctness mode only).
constexpr size_t PHASE1_MAX_QUEUE_DEPTH = 2'000'000;

// Memory pre-faulted for the order log and latency samples in benchmark mode.
// The largest level (32x) holds about 6.5 million orders.
constexpr size_t BENCHMARK_RESERVE_ORDERS = 7'000'000;

// Fallbacks. The worker passes the real values from shared/benchmarkConfig.js
// as HFT_MAX_QUEUE_DEPTH, HFT_MAX_PROCESS_NS and HFT_BREACH_DEBOUNCE.
constexpr size_t DEFAULT_BENCHMARK_QUEUE_DEPTH = 3'000;
constexpr uint64_t DEFAULT_BENCHMARK_PROCESS_NS = 5'000;
constexpr uint32_t DEFAULT_BREACH_DEBOUNCE = 3;
constexpr uint32_t HEALTH_CHECK_INTERVAL = 1'000; // orders
