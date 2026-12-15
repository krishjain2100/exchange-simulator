const { patchJob } = require('../../shared/redisStore');
const { PlatformError } = require('../errors');
const { runFleet } = require('../load/botFleet');
const { sendPoisonPill } = require('../load/poisonPill');
const { verify } = require('../verify');
const { PHASE1_DRAIN_TIMEOUT_MS } = require('../config');

// Phase 1: does the engine match orders correctly?
async function checkCorrectness(sandbox, { client, job_id }) {
    const { host, port, probeId } = sandbox;
    const sent = await runFleet(client, { job_id, host, port, hasEnded: () => sandbox.hasProbeEnded() });
    if (sent !== null) await sendPoisonPill({ host, port, probeId });

    if (!await sandbox.waitProbeFinished(PHASE1_DRAIN_TIMEOUT_MS)) {
        throw new Error(`Engine did not work through the Phase 1 backlog within ${PHASE1_DRAIN_TIMEOUT_MS / 1000}s`);
    }
    const metrics = sandbox.readMetrics();
    await patchJob(client, job_id, { phase1_metrics: metrics });

    if (metrics.shutdown_reason !== 'graceful') {
        throw new Error(await sandbox.describeFailure(metrics.shutdown_reason));
    }
    if (metrics.orders_processed !== sent) {
        throw new PlatformError(`Bots sent ${sent} orders but ${metrics.orders_processed} arrived`);
    }
    await verify(sandbox.resultsDir, sent, 'Wrong results');
    return metrics;
}

module.exports = { checkCorrectness };
