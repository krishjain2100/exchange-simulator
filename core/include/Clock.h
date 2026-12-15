#pragma once
#include <cstdint>
#include <time.h>

constexpr uint64_t kNanosPerSecond = 1'000'000'000;

inline uint64_t MonotonicNowNs() {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<uint64_t>(now.tv_sec) * kNanosPerSecond +
         static_cast<uint64_t>(now.tv_nsec);
}
