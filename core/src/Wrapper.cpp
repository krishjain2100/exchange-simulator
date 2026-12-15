// Trusted wrapper: owns the sockets, the order log, the clock and the results.
// The contestant engine is a separate process reached through EngineClient.
#include "Artifacts.h"
#include "Dispatcher.h"
#include "EngineClient.h"
#include "NetworkServer.h"
#include "RunContext.h"
#include "TradeLog.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {

RunResult RunOnce(EngineClient &engine, RunContext &ctx) {
  RunResult result;
  std::thread network([&ctx] { RunNetworkServer(ctx); });
  std::thread dispatcher([&] { RunDispatcher(engine, ctx, result); });
  network.join();
  dispatcher.join();
  return result;
}

int Fail(const char *what) {
  std::cout << "[Wrapper ERROR] " << what << std::endl;
  return 1;
}

} // namespace

int main() {
  std::cout << std::unitbuf;
  const char *channel = std::getenv("HFT_CHANNEL");

  RunContext ctx;
  EngineClient engine;
  if (!engine.Create(channel != nullptr ? channel : Channel::kDefaultName))
    return Fail("Could not create the engine channel");
  // The worker starts the contestant container when it sees this line.
  std::cout << "[Wrapper] Channel ready\n";

  if (engine.WaitReady(CONTROL_TIMEOUT_NS) != EngineClient::Status::Ok)
    return Fail("Engine did not finish Init()");

  const bool single_run = ctx.Mode() == RunMode::Correctness;
  TradeLog::Reserve(1'000'000);

  for (;;) {
    RunResult result = RunOnce(engine, ctx);
    const uint64_t probe = ctx.ProbeId();

    if (std::string(result.reason) == "graceful" &&
        !Artifacts::WriteVerification(engine, ctx, result) && !result.engine_lost)
      return Fail("Could not write verification files");

    const std::string metrics = "probe_" + std::to_string(probe) + "_metrics.txt";
    if (!Artifacts::WriteMetrics(metrics, result, ctx))
      return Fail("Could not write metrics");
    std::cout << "[Wrapper] Probe " << probe << " finished\n";

    if (single_run || result.engine_lost) {
      if (!result.engine_lost)
        engine.SendExit();
      return 0;
    }

    ctx.ResetForNextProbe();
    TradeLog::Reset();
    if (engine.Clear(CONTROL_TIMEOUT_NS) != EngineClient::Status::Ok)
      return Fail("Engine did not finish Clear()");
  }
}
