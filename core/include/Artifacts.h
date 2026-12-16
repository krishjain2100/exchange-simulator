#pragma once
#include "Dispatcher.h"
#include "EngineClient.h"

// Everything the worker reads back. Written by the wrapper process only, to a
// directory that is never mounted into the contestant container.
namespace Artifacts {

// metrics.txt: orders,trades,duration_ns,reason,p50,p90,p99
// Reorders the latencies.
bool WriteMetrics(RunResult &result);

// input_ledger.bin: every order in the sequence the engine saw it.
// payload.bin: per instrument, trade hashes followed by the final book hash.
// Updates result if the engine fails to hand over its book.
bool WriteVerification(EngineClient &engine, RunResult &result);

} // namespace Artifacts
