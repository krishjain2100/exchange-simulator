// Crash-safe job queue.
//
// A claimed job moves to a processing list and is covered by a lease that the
// worker keeps renewing. If the worker dies the lease expires, and any idle
// worker puts the job back on the queue.
const QUEUE = 'hackathon:queue';
const PROCESSING = 'hackathon:processing';
const LEASE_SECONDS = 60;
const HEARTBEAT_MS = 15_000;
const MAX_ATTEMPTS = 3;
// A job moves to the processing list just before its lease is written.
const LEASE_GRACE_MS = 10_000;

// Bot nodes only take work from workers in the same pool. Use one pool per
// machine, because a sandbox can only be reached from its own host.
const botQueueKey = (pool = process.env.BOT_POOL || 'default') => `hackathon:bot_queue:${pool}`;

const leaseKey = (jobId) => `hackathon:lease:${jobId}`;
const attemptsKey = (jobId) => `hackathon:attempts:${jobId}`;

// The consumer takes from the right, so RPUSH puts a job at the front.
const REQUEUE_IF_ABANDONED = `
if redis.call('EXISTS', KEYS[1]) == 0 and redis.call('LREM', KEYS[2], 1, ARGV[1]) == 1 then
  redis.call('RPUSH', KEYS[3], ARGV[1])
  return 1
end
return 0`;

async function claimJob(client, workerId, timeoutSeconds) {
    const raw = await client.blMove(QUEUE, PROCESSING, 'RIGHT', 'LEFT', timeoutSeconds);
    if (!raw) return null;

    let job;
    try {
        job = JSON.parse(raw);
    } catch {
        await client.lRem(PROCESSING, 1, raw);
        throw new Error('Dropped a malformed queue entry');
    }
    await client.set(leaseKey(job.job_id), workerId, { EX: LEASE_SECONDS });
    const attempt = await client.incr(attemptsKey(job.job_id));
    return { raw, job, attempt };
}

function startHeartbeat(client, workerId, jobId) {
    const timer = setInterval(() => {
        client.set(leaseKey(jobId), workerId, { EX: LEASE_SECONDS }).catch(() => { });
    }, HEARTBEAT_MS);
    return () => clearInterval(timer);
}

async function finishJob(client, { raw, job }) {
    await client.multi()
        .lRem(PROCESSING, 1, raw)
        .del([leaseKey(job.job_id), attemptsKey(job.job_id)])
        .exec();
}

async function requeueJob(client, { raw, job }) {
    await client.multi()
        .lRem(PROCESSING, 1, raw)
        .del(leaseKey(job.job_id))
        .rPush(QUEUE, raw)
        .exec();
}

// `firstSeen` is a Map the caller keeps between calls.
async function reapAbandonedJobs(client, firstSeen, now = Date.now()) {
    const entries = await client.lRange(PROCESSING, 0, -1);
    const requeued = [];
    const unleased = new Set();

    for (const raw of entries) {
        const { job_id } = JSON.parse(raw);
        if (await client.exists(leaseKey(job_id))) continue;
        unleased.add(raw);
        if (!firstSeen.has(raw)) firstSeen.set(raw, now);
        if (now - firstSeen.get(raw) < LEASE_GRACE_MS) continue;

        const moved = await client.eval(REQUEUE_IF_ABANDONED, {
            keys: [leaseKey(job_id), PROCESSING, QUEUE],
            arguments: [raw],
        });
        if (moved) requeued.push(job_id);
        unleased.delete(raw);
    }

    for (const raw of firstSeen.keys()) {
        if (!unleased.has(raw)) firstSeen.delete(raw);
    }
    return requeued;
}

module.exports = {
    QUEUE,
    PROCESSING,
    MAX_ATTEMPTS,
    botQueueKey,
    claimJob,
    startHeartbeat,
    finishJob,
    requeueJob,
    reapAbandonedJobs,
};
