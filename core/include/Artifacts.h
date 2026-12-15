#pragma once
#include "Dispatcher.h"
#include "EngineClient.h"
#include "RunContext.h"
#include <string>

// Everything the worker reads back. Written by the wrapper process only, to a
// directory that is never mounted into the contestant container.
namespace Artifacts {

// orders,trades,duration_ns,max_ops,reason,p50,p90,p99,ack_p50,ack_p90,ack_p99
bool WriteMetrics(const std::string &path, const RunResult &result, RunContext &ctx);

// input_ledger.bin: every order in the sequence the engine saw it.
// payload.bin: per instrument, trade hashes followed by the final book hash.
// Updates result if the engine fails to hand over its book.
bool WriteVerification(EngineClient &engine, RunContext &ctx, RunResult &result);

} // namespace Artifacts
