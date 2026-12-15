const test = require('node:test');
const assert = require('node:assert/strict');
const { parseEngineCsv, computeScore } = require('../shared/jobMetrics');
const { storageDriver } = require('../shared/storage');
const { findSustainedLevel } = require('../worker/phases/levelSearch');
const { summarizeRuns } = require('../worker/phases/capacity');
const { failureReason } = require('../worker/phases/steadyLoad');
const { compileErrorMessage } = require('../worker/sandbox/compile');
const { translatePath } = require('../worker/sandbox/hostPaths');
const { validateSubmission } = require('../gateway/backend/app');

test('metrics parsing rejects malformed lines', () => {
    assert.equal(parseEngineCsv('10,2,300,400,graceful,1,2,3,4,5,6\n').ack_p99, 6);
    assert.equal(parseEngineCsv('10,2,300,400,graceful,1,2,3'), null);
    assert.equal(parseEngineCsv('10,2,300,x,graceful,1,2,3,4,5,6'), null);
});

test('score rises with speed and falls with p99', () => {
    const score = (capacity_ops, p99) => computeScore({ capacity_ops, p99 }).final_score;
    assert.equal(score(1000, 0), 1000);
    assert.ok(score(1001000, 600) > score(1000000, 600));
    assert.ok(score(1000000, 600) > score(1000000, 900));
});

test('disturbed capacity runs do not change the result', () => {
    const run = (ops, p99) => ({ ops, p50: 1, p90: 2, p99 });
    const summary = summarizeRuns([run(1000, 300), run(400, 900), run(950, 350)]);
    assert.equal(summary.capacity_ops, 1000);
    assert.equal(summary.p99, 300);
    assert.equal(summary.spread_percent, 60);
});

// An engine that sustains every level up to `limit`.
const sustainsUpTo = (limit) => async (level) => ({
    level, passed: level <= limit, fail_reason: level <= limit ? null : 'health_breach_latency',
});

test('search finds the exact sustained level', async () => {
    for (const limit of [1, 3, 4, 10, 18, 31, 32]) {
        const { peak, failure } = await findSustainedLevel(sustainsUpTo(limit));
        assert.equal(peak.level, limit);
        assert.equal(failure === null, limit === 32);
    }
    assert.equal((await findSustainedLevel(sustainsUpTo(0))).peak, null);
});

test('a level needs two passes out of three', async () => {
    const withAttemptsAt8 = (outcomes) => async (level, attempt) => ({
        level, passed: level === 8 ? outcomes[attempt - 1] : level < 8, fail_reason: 'health_breach_latency',
    });
    const peakWith = async (outcomes) => (await findSustainedLevel(withAttemptsAt8(outcomes))).peak.level;
    assert.equal(await peakWith([false, true, true]), 8);
    assert.equal(await peakWith([true, false, true]), 8);
    assert.equal(await peakWith([false, false, true]), 7);
});

test('a lucky pass at a failed level does not replace the sustained result', async () => {
    const { peak } = await findSustainedLevel(async (level, attempt) => ({
        level, id: `${level}x`, passed: level < 8 || (level === 8 && attempt === 1), fail_reason: 'x',
    }));
    assert.equal(peak.id, '7x');
});

test('search stops at once when the engine dies, keeping the last good level', async () => {
    const tried = new Set();
    const { peak } = await findSustainedLevel(async (level) => {
        tried.add(level);
        return { level, passed: level < 12, engineLost: level >= 12, fail_reason: 'sla_breach' };
    });
    assert.deepEqual([...tried], [4, 8, 12]);
    assert.equal(peak.level, 8);
});

test('a level fails when load is short or orders go missing', () => {
    const metrics = { shutdown_reason: 'graceful', orders_processed: 800000, trades_executed: 5 };
    assert.equal(failureReason({ metrics, sent: 800000, targetOps: 80000 }), null);
    assert.equal(failureReason({ metrics, sent: 800001, targetOps: 80000 }), 'orders_lost');
    assert.equal(failureReason({ metrics, sent: 800000, targetOps: 160000 }), 'load_shortfall');
    assert.equal(failureReason({ metrics, sent: null, targetOps: 80000 }), 'replay_error');
});

test('host paths resolve through the most specific mount', () => {
    const mounts = [{ Destination: '/workspace', Source: '/a' }, { Destination: '/workspace/data/jobs', Source: '/My Files/run' }];
    assert.equal(translatePath('/workspace/data/jobs/job_1', mounts), '/My Files/run/job_1');
    assert.equal(translatePath('/x', null), '/x');
    assert.throws(() => translatePath('/elsewhere', mounts), /not on a host mount/);
});

test('compile errors show the error lines', () => {
    assert.match(compileErrorMessage('In file x\nsubmission.cpp:3: error: expected ;\nnote: y'), /: submission\.cpp:3: error: expected ;$/);
});

test('storage defaults to Redis without a bucket', () => {
    assert.equal(storageDriver({}), 'redis');
    assert.equal(storageDriver({ S3_BUCKET_NAME: 'b' }), 's3');
    assert.throws(() => storageDriver({ STORAGE_DRIVER: 's3' }));
});

test('submissions are validated', () => {
    const file = { originalname: 'a.cpp', size: 10 };
    assert.equal(validateSubmission('Team', file), null);
    assert.ok(validateSubmission('', file));
    assert.ok(validateSubmission('x'.repeat(41), file));
    assert.ok(validateSubmission('Team', undefined));
    assert.ok(validateSubmission('Team', { ...file, originalname: 'a.exe' }));
});
