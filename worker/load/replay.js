const { sendPoisonPill } = require('./poisonPill');
const { runChild } = require('../runChild');
const { PlatformError } = require('../errors');
const { BOT_REPLAY_BINARY, PROBE_FINISH_TIMEOUT_MS } = require('../config');

// How many orders were delivered, or null if the replay failed. That is normal
// when the wrapper ends a run early and hangs up.
async function replay(sandbox, orderFile) {
    try {
        const stdout = await runChild(BOT_REPLAY_BINARY, [sandbox.host, sandbox.port, orderFile]);
        return Number(stdout.match(/Orders sent: (\d+)/)[1]);
    } catch {
        return null;
    }
}

// Sends one order file to the engine and returns what the wrapper measured.
async function runProbe(sandbox, orderFile) {
    const { probeId, host, port } = sandbox;
    const sent = await replay(sandbox, orderFile);

    await sendPoisonPill({ host, port, probeId });
    if (!await sandbox.waitProbeFinished(PROBE_FINISH_TIMEOUT_MS)) {
        if (sandbox.isWorkingThroughLoad()) {
            throw new Error(`Engine is too slow: it did not process ${sent} orders within ${PROBE_FINISH_TIMEOUT_MS / 1000}s`);
        }
        throw new PlatformError(`Probe ${probeId} did not finish: ${sandbox.wrapper.output.slice(-300)}`);
    }
    return { sent, metrics: sandbox.readMetrics() };
}

module.exports = { runProbe };
