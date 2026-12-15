const test = require('node:test');
const assert = require('node:assert/strict');
const { parseEngineCsv, computeScore } = require('../shared/jobMetrics');
const { storageDriver } = require('../shared/storage');
const { summarizeRuns } = require('../worker/phases/capacity');
const { compileErrorMessage } = require('../worker/sandbox/compile');
const { translatePath } = require('../worker/sandbox/hostPaths');
const { validateSubmission } = require('../gateway/backend/app');

test('metrics parsing rejects malformed lines', () => {
    assert.equal(parseEngineCsv('10,2,300,graceful,1,2,3\n').p99, 3);
    assert.equal(parseEngineCsv('10,2,300,graceful,1,2'), null);
    assert.equal(parseEngineCsv('10,2,x,graceful,1,2,3'), null);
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
