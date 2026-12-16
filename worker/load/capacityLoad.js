const { randomInt } = require('crypto');
const createLogger = require('../../shared/logger');
const { CAPACITY_LOAD_BINARY, CAPACITY_ORDERS, PROBE_FINISH_TIMEOUT_MS } = require('../config');
const { PlatformError } = require('../errors');
const { runChild } = require('../runChild');
const { sendPoisonPill } = require('./poisonPill');

const log = createLogger('Worker');
const MAX_SEED = 2 ** 32;

async function sendOrders({ host, port }) {
    const seed = randomInt(MAX_SEED);
    log.info(`Sending ${CAPACITY_ORDERS} orders from seed ${seed}`);
    try {
        await runChild(CAPACITY_LOAD_BINARY, [host, port, CAPACITY_ORDERS, seed]);
    } catch (err) {
        // Normal if the engine failed early. The wrapper's report says why.
        log.warn(`Not all orders were sent: ${err.message}`);
    }
}

// Returns once the engine has worked through the load, with its size.
async function runCapacityLoad(sandbox) {
    const { host, port, probeId } = sandbox;
    await sendOrders(sandbox);
    await sendPoisonPill({ host, port, probeId });

    if (!await sandbox.waitProbeFinished(PROBE_FINISH_TIMEOUT_MS)) {
        if (sandbox.hasReceivedLoad()) {
            throw new Error(`Engine is too slow: it did not process ${CAPACITY_ORDERS} orders within ${PROBE_FINISH_TIMEOUT_MS / 1000}s`);
        }
        throw new PlatformError(`Probe ${probeId} did not finish: ${sandbox.wrapper.output.slice(-300)}`);
    }
    return CAPACITY_ORDERS;
}

module.exports = { runCapacityLoad };
