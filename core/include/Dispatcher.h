#pragma once
#include "EngineClient.h"
#include "RunContext.h"
#include <cstdint>

struct RunResult {
  const char *reason = "graceful";
  uint64_t orders = 0;
  uint64_t trades = 0;
  uint64_t duration_ns = 0;
  uint64_t max_ops = 0;

  // The engine stopped answering or broke the protocol; it can't be reused.
  bool engine_lost = false;
};

void RunDispatcher(EngineClient &engine, RunContext &ctx, RunResult &result);
