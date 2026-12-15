const net = require('net');

const ORDER_BYTES = 32;
const POISON_TYPE = 9;
const TYPE_OFFSET = 27;

// Probes are numbered from 1. The wrapper ignores a pill meant for another
// probe, so it is always safe to send one after the load, even if the probe
// has already ended by itself.
function buildPoisonPillBuffer(probeId) {
    const buf = Buffer.alloc(ORDER_BYTES);
    buf.writeBigUInt64LE(BigInt(probeId), 0);
    buf.writeUInt8(POISON_TYPE, TYPE_OFFSET);
    return buf;
}

function sendPoisonPill({ host, port, probeId }) {
    return new Promise((resolve) => {
        const client = net.connect({ host, port });
        client.setTimeout(3000);
        client.on('connect', () => client.end(buildPoisonPillBuffer(probeId)));
        client.on('timeout', () => client.destroy());
        client.on('error', () => { });
        client.on('close', () => resolve());
        client.resume();
    });
}

module.exports = { buildPoisonPillBuffer, sendPoisonPill };
