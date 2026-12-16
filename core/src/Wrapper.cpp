// Trusted wrapper: owns the orders, the clock and the results. The contestant
// engine is a separate process reached through EngineClient.
#include "Artifacts.h"
#include "Constants.h"
#include "Dispatcher.h"
#include "EngineClient.h"
#include "NetworkServer.h"
#include "OrderGenerator.h"
#include "OrderQueue.h"
#include "TradeLog.h"
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <thread>

namespace {

int Fail(const char *what) {
  std::cout << "[Wrapper ERROR] " << what << std::endl;
  return 1;
}

bool IsCapacityMode() {
  const char *mode = std::getenv("HFT_RUN_MODE");
  return mode != nullptr && std::string(mode) == RUN_MODE_CAPACITY;
}

// Writes the files the worker reads. False if they could not be written.
bool SaveResults(EngineClient &engine, RunResult &result) {
  const bool is_complete = std::string(result.reason) == "graceful";
  if (is_complete && !Artifacts::WriteVerification(engine, result) && !result.engine_lost)
    return false;
  return Artifacts::WriteMetrics(result);
}

// One run, with orders sent by the bots.
int RunCorrectness(EngineClient &engine) {
  OrderQueue queue;
  std::thread network([&queue] { RunNetworkServer(queue); });
  RunResult result = RunAsOrdersArrive(engine, queue);
  queue.Stop(); // In case the run failed while the bots were still sending.
  network.join();

  if (!SaveResults(engine, result))
    return Fail("Could not write the results");
  std::cout << "[Wrapper] Run 1 finished\n";
  if (!result.engine_lost)
    engine.SendExit();
  return 0;
}

// The worker asks for a run by writing its number of orders to stdin. Every run
// gets new orders, because an engine that has seen them before could replay its
// answers instead of matching.
int RunCapacity(EngineClient &engine) {
  std::cout << "[Wrapper] Ready\n";
  size_t order_count = 0;
  for (int run = 1; std::cin >> order_count; ++run) {
    const uint32_t seed = std::random_device{}();
    std::cout << "[Wrapper] Run " << run << " uses seed " << seed << "\n";
    RunResult result = RunFlatOut(engine, GenerateOrders(order_count, seed));

    if (!SaveResults(engine, result))
      return Fail("Could not write the results");
    std::cout << "[Wrapper] Run " << run << " finished\n";
    if (result.engine_lost)
      return 0;
  }
  engine.SendExit();
  return 0;
}

} // namespace

int main() {
  std::cout << std::unitbuf;
  const char *channel = std::getenv("HFT_CHANNEL");

  EngineClient engine;
  if (!engine.Create(channel != nullptr ? channel : Channel::kDefaultName))
    return Fail("Could not create the engine channel");
  // The worker starts the contestant container when it sees this line.
  std::cout << "[Wrapper] Channel ready\n";

  if (engine.WaitReady(CONTROL_TIMEOUT_NS) != EngineClient::Status::Ok)
    return Fail("Engine did not finish Init()");

  TradeLog::Reserve(1'000'000);
  return IsCapacityMode() ? RunCapacity(engine) : RunCorrectness(engine);
}
