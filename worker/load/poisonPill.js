const net = require('net');

const ORDER_BYTES = 32;
const POISON_TYPE = 9;
const TYPE_OFFSET = 27;

// Tells the wrapper that the bots have sent everything.
function buildPoisonPillBuffer() {
    const buf = Buffer.alloc(ORDER_BYTES);
    buf.writeUInt8(POISON_TYPE, TYPE_OFFSET);
    return buf;
}

function sendPoisonPill({ host, port }) {
    return new Promise((resolve) => {
        const client = net.connect({ host, port });
        client.setTimeout(3000);
        client.on('connect', () => client.end(buildPoisonPillBuffer()));
        client.on('timeout', () => client.destroy());
        client.on('error', () => { });
        client.on('close', () => resolve());
        client.resume();
    });
}

module.exports = { buildPoisonPillBuffer, sendPoisonPill };
