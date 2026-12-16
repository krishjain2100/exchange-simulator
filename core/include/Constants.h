#pragma once
#include <cstddef>
#include <cstdint>

constexpr int NUM_INSTRUMENTS = 4;
constexpr int SHARD_COUNT = NUM_INSTRUMENTS + 1;

// The HFT_RUN_MODE value for capacity runs. Only the trusted wrapper sees it.
constexpr const char *RUN_MODE_CAPACITY = "capacity";

// An engine that takes longer than this on one order has failed the run.
constexpr uint64_t SLA_THRESHOLD_NS = 1'000'000'000;

// Init(), Clear() and GetRestingOrders() are allowed to be slow.
constexpr uint64_t CONTROL_TIMEOUT_NS = 60'000'000'000;

// A correctness run stops if the engine falls this many orders behind the bots.
constexpr size_t MAX_QUEUE_DEPTH = 2'000'000;

// Room for more orders than that. Must be a power of two.
constexpr size_t ORDER_QUEUE_CAPACITY = 1 << 22; // 4,194,304

// Memory set aside for a correctness run's order log.
constexpr size_t RESERVED_ORDERS = 2'000'000;
