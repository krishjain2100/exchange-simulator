const fs = require('fs');
const path = require('path');
const { sendPoisonPill } = require('./poisonPill');
const { runChild } = require('../runChild');
const { PlatformError } = require('../errors');
const { BOT_REPLAY_BINARY, PROBE_FINISH_TIMEOUT_MS } = require('../config');

// How many orders were delivered, or null if the replay failed. That is normal
// when the wrapper stops an overloaded engine and hangs up.
async function replay(sandbox, orderFile, modeArgs) {
    try {
        const stdout = await runChild(BOT_REPLAY_BINARY, [
            sandbox.host, sandbox.port, orderFile, ...modeArgs,
        ]);
        return Number(stdout.match(/Orders sent: (\d+)/)[1]);
    } catch {
        return null;
    }
}

// Sends one order file to the engine and returns what the wrapper measured.
async function runProbe(sandbox, orderFile, modeArgs) {
    const { probeId, host, port } = sandbox;
    const sent = await replay(sandbox, orderFile, modeArgs);

    await sendPoisonPill({ host, port, probeId });
    if (!await sandbox.waitProbeFinished(PROBE_FINISH_TIMEOUT_MS)) {
        throw new PlatformError(`Probe ${probeId} did not finish: ${sandbox.wrapper.output.slice(-300)}`);
    }
    return { sent, metrics: sandbox.readMetrics() };
}

const verificationDir = (sandbox, name) => path.join(sandbox.resultsDir, 'to_verify', name);

// Keeps what the verifier needs, because the next probe overwrites these files.
function saveForVerification(sandbox, name) {
    const dir = verificationDir(sandbox, name);
    fs.mkdirSync(dir, { recursive: true });
    for (const file of ['input_ledger.bin', 'payload.bin']) {
        fs.renameSync(path.join(sandbox.resultsDir, file), path.join(dir, file));
    }
}

module.exports = { runProbe, saveForVerification, verificationDir };
