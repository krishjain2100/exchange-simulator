// How fast can the engine go? The whole order file is queued first, then the
// engine runs through it flat out. The load generator is never the bottleneck,
// and every engine gets exactly the same sequence, so results are repeatable.
const createLogger = require('../../shared/logger');
const { PlatformError } = require('../errors');
const { runProbe } = require('../load/replay');
const { verify } = require('../verify');
const { CAPACITY_FILE, CAPACITY_RUNS } = require('../config');

const log = createLogger('Worker');

// Interference from the host can only slow a run down, so the best value over
// several identical runs is the closest to what the engine can really do.
function summarizeRuns(runs) {
    const rates = runs.map((run) => run.ops);
    const fastest = Math.max(...rates);
    const lowest = (field) => Math.min(...runs.map((run) => run[field]));
    return {
        capacity_ops: fastest,
        p50: lowest('p50'),
        p90: lowest('p90'),
        p99: lowest('p99'),
        spread_percent: Math.round(1000 * (fastest - Math.min(...rates)) / fastest) / 10,
    };
}

async function runOnce(sandbox) {
    const { sent, metrics } = await runProbe(sandbox, CAPACITY_FILE, ['--sequential']);
    if (metrics.shutdown_reason !== 'graceful') {
        throw new Error(await sandbox.describeFailure(metrics.shutdown_reason));
    }
    if (metrics.orders_processed !== sent) {
        throw new PlatformError(`Sent ${sent} orders but ${metrics.orders_processed} arrived`);
    }
    // Every run is checked: skipping work would make an engine look fast.
    await verify(sandbox.resultsDir, sent, 'Wrong results under full load');

    return {
        ops: Math.floor(metrics.orders_processed * 1e9 / metrics.processing_duration_ns),
        p50: metrics.p50,
        p90: metrics.p90,
        p99: metrics.p99,
    };
}

async function measureCapacity(sandbox) {
    const runs = [];
    while (runs.length < CAPACITY_RUNS) {
        const run = await runOnce(sandbox);
        runs.push(run);
        log.info(`Capacity run ${runs.length}: ${run.ops} orders/s | p99 ${run.p99} ns`);
        if (runs.length < CAPACITY_RUNS) await sandbox.nextProbe();
    }
    return summarizeRuns(runs);
}

module.exports = { measureCapacity, summarizeRuns };
