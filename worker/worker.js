const redis = require('redis');
const os = require('os');
const path = require('path');
const { randomUUID } = require('crypto');
require('dotenv').config({ path: path.resolve(__dirname, '../.env'), quiet: true });
const s3Sdk = require('@aws-sdk/client-s3');
const { processJob } = require('./jobRunner');
const { removeAllContainersSync } = require('./sandbox/containers');
const { connectRedisWithRetry, patchJob } = require('../shared/redisStore');
const { createStorage } = require('../shared/storage');
const queue = require('../shared/jobQueue');
const createLogger = require('../shared/logger');

const log = createLogger('Worker');
const workerId = `${os.hostname()}-${randomUUID().slice(0, 8)}`;
const CLAIM_TIMEOUT_SECONDS = 5;

let current = null;

async function runClaimed(client, storage, claim) {
    const { job, attempt } = claim;
    if (attempt > queue.MAX_ATTEMPTS) {
        // Reached only if the job keeps taking its worker down with it.
        await patchJob(client, job.job_id, {
            status: 'failed', finished_at: Date.now(), error: 'Platform error: the job did not survive repeated attempts',
        });
        return queue.finishJob(client, claim);
    }

    try {
        await processJob(job, { client, storage });
        await queue.finishJob(client, claim);
    } catch (err) {
        log.error(`${job.job_id} attempt ${attempt}/${queue.MAX_ATTEMPTS}: ${err.message}`);
        if (attempt < queue.MAX_ATTEMPTS) {
            await patchJob(client, job.job_id, { status: 'queued' });
            await queue.requeueJob(client, claim);
        } else {
            await patchJob(client, job.job_id, {
                status: 'failed', finished_at: Date.now(), error: `Platform error: ${err.message}`.slice(0, 2000),
            });
            await queue.finishJob(client, claim);
        }
    }
}

async function main() {
    if (!process.env.REDIS_URL) throw new Error('REDIS_URL is not set');
    const client = redis.createClient({ url: process.env.REDIS_URL });
    await connectRedisWithRetry(client, { label: 'Worker' });
    const storage = createStorage({ redisClient: client, s3Sdk });
    log.info(`${workerId} ready (storage: ${storage.driver})`);

    // Hand the job back before killing its containers: otherwise the run would
    // see them vanish and blame the submission.
    const shutdown = async () => {
        log.info('Shutting down');
        if (current) {
            await queue.requeueJob(client, current).catch(() => { });
            await patchJob(client, current.job.job_id, { status: 'queued' }).catch(() => { });
        }
        removeAllContainersSync();
        process.exit(0);
    };
    process.on('SIGTERM', shutdown);
    process.on('SIGINT', shutdown);

    const firstSeen = new Map();
    while (true) {
        try {
            for (const id of await queue.reapAbandonedJobs(client, firstSeen)) {
                log.warn(`Requeued ${id}: its worker disappeared`);
            }
            current = await queue.claimJob(client, workerId, CLAIM_TIMEOUT_SECONDS);
            if (!current) continue;
            const stopHeartbeat = queue.startHeartbeat(client, workerId, current.job.job_id);
            try {
                await runClaimed(client, storage, current);
            } finally {
                stopHeartbeat();
                current = null;
            }
        } catch (err) {
            log.error('Queue error:', err.message);
            await new Promise((r) => setTimeout(r, 1000));
        }
    }
}

main().catch((err) => {
    log.error(err.message);
    process.exit(1);
});
