// Needs a scratch Redis: TEST_REDIS_URL=redis://127.0.0.1:6390 (it is flushed).
const test = require('node:test');
const assert = require('node:assert/strict');
const { createRequire } = require('module');
const redis = createRequire(require.resolve('../worker/worker.js'))('redis');
const queue = require('../shared/jobQueue');
const store = require('../shared/redisStore');

const url = process.env.TEST_REDIS_URL;

test('job queue and leaderboard', { skip: !url && 'TEST_REDIS_URL is not set' }, async (t) => {
    const client = redis.createClient({ url });
    await client.connect();
    t.after(() => client.close());
    t.beforeEach(() => client.flushDb());

    await t.test('jobs run in order and leave nothing behind', async () => {
        await store.submitJob(client, { job_id: 'job_1', team: 'a' });
        await store.submitJob(client, { job_id: 'job_2', team: 'b' });
        const claim = await queue.claimJob(client, 'w1', 1);
        assert.equal(claim.job.job_id, 'job_1');
        assert.equal((await store.getJob(client, 'job_1')).status, 'queued');
        await queue.finishJob(client, claim);
        assert.equal(await client.lLen(queue.PROCESSING), 0);
        assert.equal(await client.lLen(queue.QUEUE), 1);
    });

    await t.test('a dead worker\'s job is requeued once, a live one\'s is not', async () => {
        await store.submitJob(client, { job_id: 'job_1', team: 'a' });
        await store.submitJob(client, { job_id: 'job_2', team: 'b' });
        await queue.claimJob(client, 'dead', 1);
        await queue.claimJob(client, 'alive', 1);
        await client.del('hackathon:lease:job_1');

        const seenA = new Map();
        const seenB = new Map();
        assert.deepEqual(await queue.reapAbandonedJobs(client, seenA, 0), []);
        assert.deepEqual(await queue.reapAbandonedJobs(client, seenB, 0), []);
        assert.deepEqual(await queue.reapAbandonedJobs(client, seenA, 20_000), ['job_1']);
        assert.deepEqual(await queue.reapAbandonedJobs(client, seenB, 20_000), []);

        const again = await queue.claimJob(client, 'w2', 1);
        assert.equal(again.job.job_id, 'job_1');
        assert.equal(again.attempt, 2);
    });

    await t.test('only a better score replaces the team best', async () => {
        const run = (id, final_score) => ({ team: 'a', best_job_id: id, score_metrics: { final_score } });
        assert.equal(await store.trySetTeamBest(client, 'a', run('x', 100)), true);
        assert.equal(await store.trySetTeamBest(client, 'a', run('y', 90)), false);
        assert.equal(await store.trySetTeamBest(client, 'a', run('z', 110)), true);
        assert.deepEqual((await store.fetchLeaderboard(client)).map((e) => e.best_job_id), ['z']);
    });
});
