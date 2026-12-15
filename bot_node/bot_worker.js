const redis = require('redis');
const { spawn } = require('child_process');
const path = require('path');
require('dotenv').config({ path: path.resolve(__dirname, '../.env'), quiet: true });
const { botQueueKey } = require('../shared/jobQueue');
const { connectRedisWithRetry } = require('../shared/redisStore');

const BOT_FLEET = process.env.BOT_FLEET_BINARY || path.resolve(__dirname, '../build/bot_fleet');
const RESULT_TTL_SECONDS = 600;

function runBotFleet(ticket) {
    return new Promise((resolve) => {
        const proc = spawn(BOT_FLEET, [
            ticket.target_ip, ticket.target_port, ticket.bots, ticket.shard, ticket.shards,
        ].map(String));
        let stdout = '';
        proc.stdout.on('data', (d) => {
            stdout += d;
            process.stdout.write(`[Fleet ${ticket.job_id}] ${d}`);
        });
        proc.stderr.on('data', (d) => process.stderr.write(`[Fleet ${ticket.job_id}] ${d}`));
        proc.on('error', (err) => resolve({ error: err.message }));
        proc.on('close', (code, signal) => {
            const m = stdout.match(/Result: sent=(\d+) connect_failures=(\d+) dropped=([01])/);
            if (!m) return resolve({ error: `bot_fleet exited with ${signal || `code ${code}`}` });
            resolve({ sent: Number(m[1]), connect_failures: Number(m[2]), dropped: m[3] === '1' });
        });
    });
}

async function handleTicket(client, ticket) {
    const result = await runBotFleet(ticket);
    if (result.error) console.error('[Bot Node] Fleet error:', result.error);
    await client.multi()
        .rPush(ticket.result_key, JSON.stringify(result))
        .expire(ticket.result_key, RESULT_TTL_SECONDS)
        .exec();
}

async function startBotWorker() {
    if (!process.env.REDIS_URL) {
        console.error('[Bot Node] REDIS_URL is not set');
        process.exit(1);
    }
    // brPop blocks its connection, so results go out on a second one.
    const queueClient = redis.createClient({ url: process.env.REDIS_URL });
    const resultClient = queueClient.duplicate();
    await connectRedisWithRetry(queueClient, { label: 'Bot Node' });
    await connectRedisWithRetry(resultClient, { label: 'Bot Node results' });
    console.log('[Bot Node] Ready');

    while (true) {
        try {
            const { element } = await queueClient.brPop(botQueueKey(), 0);
            const ticket = JSON.parse(element);
            if (Date.now() > ticket.expires_at) continue; // The worker gave up on it.
            handleTicket(resultClient, ticket).catch((err) => {
                console.error('[Bot Node] Could not report fleet result:', err.message);
            });
        } catch (err) {
            console.error('[Bot Node] Queue error:', err.message);
            await new Promise((r) => setTimeout(r, 1000));
        }
    }
}

startBotWorker().catch((err) => {
    console.error(err.message);
    process.exit(1);
});
