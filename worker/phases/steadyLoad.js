const { runProbe, saveForVerification, verificationDir } = require('../load/replay');
const {
    BENCHMARK_LEVEL_TOTAL_MS,
    BENCHMARK_MIN_THROUGHPUT_FRACTION,
    targetOpsForMultiplier,
    levelFilePath,
} = require('../config');
const { findSustainedLevel } = require('./levelSearch');
const { verify } = require('../verify');
const { patchJob } = require('../../shared/redisStore');

const ENGINE_LOST_REASONS = ['sla_breach', 'protocol_violation'];

// Returns null when the level passed.
function failureReason({ metrics, sent, targetOps }) {
    const minimumOrders = targetOps * (BENCHMARK_LEVEL_TOTAL_MS / 1000) * BENCHMARK_MIN_THROUGHPUT_FRACTION;

    if (metrics.shutdown_reason !== 'graceful') return metrics.shutdown_reason;
    if (sent === null) return 'replay_error';
    if (metrics.orders_processed !== sent) return 'orders_lost';
    if (sent < minimumOrders) return 'load_shortfall';
    if (metrics.trades_executed === 0) return 'zero_trades';
    return null;
}

// Can the engine keep up with this level?
async function probeLevel(sandbox, level) {
    const targetOps = targetOpsForMultiplier(level);
    const { sent, metrics } = await runProbe(sandbox, levelFilePath(level), ['--paced', targetOps, BENCHMARK_LEVEL_TOTAL_MS]);
    const fail_reason = failureReason({ metrics, sent, targetOps });
    const passed = fail_reason === null;
    const result = { level, metrics, fail_reason, passed, engineLost: false, crash: null };

    if (passed) {
        // Per level: a lucky pass at a level that ends up failing must not
        // replace the files of the level that was sustained.
        const name = `${level}x`;
        saveForVerification(sandbox, name);
        result.verificationDir = verificationDir(sandbox, name);
    }

    if (ENGINE_LOST_REASONS.includes(metrics.shutdown_reason)) {
        result.engineLost = true;
        result.crash = await sandbox.describeFailure(metrics.shutdown_reason);
    } else {
        await sandbox.nextProbe();
    }
    return result;
}

// What steady load can the engine sustain? Shown on the leaderboard,
// but not scored, because it also depends on how busy the host is.
async function measureSustainedLoad(sandbox, { client, job_id }) {
    const { peak, failure } = await findSustainedLevel(async (level, attempt) => {
        await patchJob(client, job_id, { status: `phase2_running (${level}x - attempt ${attempt})` });
        return probeLevel(sandbox, level);
    });
    if (!peak) {
        throw new Error(failure.crash ?? `Engine could not sustain the lowest load (${failure.fail_reason})`);
    }
    await verify(peak.verificationDir, peak.metrics.orders_processed, 'Wrong results under steady load');

    return {
        ...peak.metrics,
        peak_multiplier: peak.level,
        // What stopped the engine from going higher.
        shutdown_reason: failure ? failure.fail_reason : 'graceful',
    };
}

module.exports = { measureSustainedLoad, failureReason };
