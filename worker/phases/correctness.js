// Phase 1: does the engine match orders correctly?
const { patchJob } = require('../../shared/redisStore');
const { PHASE1_DRAIN_TIMEOUT_MS } = require('../config');
const { PlatformError } = require('../errors');
const { runFleet } = require('../load/botFleet');
const { sendPoisonPill } = require('../load/poisonPill');
const { Sandbox } = require('../sandbox/Sandbox');
const { verify } = require('../verify');

// Returns the number of orders sent, or null if the engine failed under them.
async function sendBotOrders(sandbox, { client, job_id }) {
    const { host, port, probeId } = sandbox;
    const sent = await runFleet(client, { job_id, host, port, hasEnded: () => sandbox.hasProbeEnded() });
    if (sent !== null) await sendPoisonPill({ host, port, probeId });

    if (!await sandbox.waitProbeFinished(PHASE1_DRAIN_TIMEOUT_MS)) {
        throw new Error(`Engine did not work through the Phase 1 backlog within ${PHASE1_DRAIN_TIMEOUT_MS / 1000}s`);
    }
    return sent;
}

async function checkCorrectness({ job_id, jobDir, client }) {
    return Sandbox.use({ job_id, jobDir, mode: 'correctness' }, async (sandbox) => {
        const sent = await sendBotOrders(sandbox, { client, job_id });
        const metrics = sandbox.readMetrics();
        const { orders_processed, trades_executed } = metrics;
        const phase1_metrics = { orders_processed, trades_executed };
        // Saved now, so a failed run still shows them.
        await patchJob(client, job_id, { phase1_metrics });

        await sandbox.assertFinishedCleanly(metrics);
        if (orders_processed !== sent) {
            throw new PlatformError(`Bots sent ${sent} orders but ${orders_processed} arrived`);
        }
        await verify(sandbox.resultsDir, sent, 'Wrong results');
        return phase1_metrics;
    });
}

module.exports = { checkCorrectness };
