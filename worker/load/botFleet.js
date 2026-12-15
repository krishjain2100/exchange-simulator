// Phase 1 load: hand tickets to the bot nodes and wait for their reports.
const { randomUUID } = require('crypto');
const { botQueueKey } = require('../../shared/jobQueue');
const { PlatformError } = require('../errors');
const { FLEET_BOTS, FLEET_SHARDS, FLEET_TIMEOUT_MS } = require('../config');

const POLL_MS = 200;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const queueTickets = (client, ticket) => Promise.all(
    Array.from({ length: FLEET_SHARDS }, (_, shard) => client.lPush(
        botQueueKey(), JSON.stringify({ ...ticket, shard, shards: FLEET_SHARDS, bots: FLEET_BOTS }),
    )),
);

function checkFleetResult({ error, connect_failures, dropped }) {
    if (error) throw new PlatformError(`Bot fleet failed: ${error}`);
    if (connect_failures) throw new PlatformError(`${connect_failures} bots could not connect`);
    if (dropped) throw new PlatformError('A bot lost its connection to the engine');
}

// Returns the number of orders sent, or null if the run ended early.
async function runFleet(client, { job_id, host, port, hasEnded }) {
    const resultKey = `hackathon:fleet:${job_id}:${randomUUID()}`;
    const deadline = Date.now() + FLEET_TIMEOUT_MS;
    await queueTickets(client, {
        job_id, target_ip: host, target_port: port, result_key: resultKey, expires_at: deadline,
    });

    while (await client.lLen(resultKey) < FLEET_SHARDS) {
        if (hasEnded()) return null;
        if (Date.now() > deadline) {
            throw new PlatformError('The bot fleet did not report back. Is a bot node running?');
        }
        await sleep(POLL_MS);
    }
    const results = (await client.lRange(resultKey, 0, -1)).map((raw) => JSON.parse(raw));

    // An engine failure also drops the bots; give the wrapper time to say so.
    if (results.some((result) => result.dropped)) await sleep(1000);
    if (hasEnded()) return null;

    results.forEach(checkFleetResult);
    return results.reduce((total, result) => total + result.sent, 0);
}

module.exports = { runFleet };
