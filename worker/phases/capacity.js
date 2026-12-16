// Phase 2: how fast can the engine go? The whole load is queued first, then the
// engine runs through it flat out, so the load generator is never the bottleneck.
const fs = require('fs');
const path = require('path');
const createLogger = require('../../shared/logger');
const { computeScore } = require('../../shared/jobMetrics');
const { CAPACITY_MIN_RUNS, CAPACITY_MAX_RUNS, CAPACITY_ORDERS } = require('../config');
const { PlatformError } = require('../errors');
const { runCapacityLoad } = require('../load/capacityLoad');
const { Sandbox } = require('../sandbox/Sandbox');
const { verify } = require('../verify');

const log = createLogger('Worker');

// The score has settled once this many of the best runs are this close together.
const AGREEING_RUNS = 3;
const AGREEMENT = 0.98;

const scoreOf = (run) => computeScore(run).final_score;

async function runOnce(sandbox) {
    const sent = await runCapacityLoad(sandbox);
    const metrics = sandbox.readMetrics();

    await sandbox.assertFinishedCleanly(metrics);
    if (metrics.orders_processed !== sent) {
        throw new PlatformError(`Sent ${sent} orders but ${metrics.orders_processed} arrived`);
    }
    const { p50, p90, p99, processing_duration_ns } = metrics;
    return { capacity_ops: Math.floor(sent * 1e9 / processing_duration_ns), p50, p90, p99 };
}

function hasSettled(runs) {
    if (runs.length < CAPACITY_MIN_RUNS) return false;
    const scores = runs.map(scoreOf).sort((a, b) => b - a);
    return scores[AGREEING_RUNS - 1] >= scores[0] * AGREEMENT;
}

// Other activity on the machine can only slow a run down, so the best run is the
// closest to what the engine can really do.
function bestOf(runs) {
    return runs.reduce((best, run) => (scoreOf(run) > scoreOf(best) ? run : best));
}

function spreadPercent(runs) {
    const speeds = runs.map((run) => run.capacity_ops);
    return Number((100 * (1 - Math.min(...speeds) / Math.max(...speeds))).toFixed(1));
}

// The next run overwrites the files in the results directory.
function keepForVerifier(resultsDir, bestRunDir) {
    fs.mkdirSync(bestRunDir, { recursive: true });
    for (const file of ['input_ledger.bin', 'payload.bin']) {
        fs.renameSync(path.join(resultsDir, file), path.join(bestRunDir, file));
    }
}

async function measureCapacity({ job_id, jobDir }) {
    const bestRunDir = path.join(jobDir, 'best_run');

    const runs = await Sandbox.use({ job_id, jobDir, mode: 'capacity' }, async (sandbox) => {
        const finished = [];
        while (finished.length < CAPACITY_MAX_RUNS && !hasSettled(finished)) {
            if (finished.length > 0) await sandbox.nextProbe();
            const run = await runOnce(sandbox);
            finished.push(run);
            if (bestOf(finished) === run) keepForVerifier(sandbox.resultsDir, bestRunDir);
            log.info(`Capacity run ${finished.length}: ${run.capacity_ops} orders/s | p99 ${run.p99} ns`);
        }
        return finished;
    });

    // Skipping work makes an engine look fast. Only the best run counts towards
    // the score, so it is the only one worth cheating in.
    await verify(bestRunDir, CAPACITY_ORDERS, 'Wrong results under full load');
    return { ...bestOf(runs), runs: runs.length, spread_percent: spreadPercent(runs) };
}

module.exports = { measureCapacity, bestOf, hasSettled, spreadPercent };
