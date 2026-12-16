const fs = require('fs');
const path = require('path');
const createLogger = require('../shared/logger');
const { computeScore } = require('../shared/jobMetrics');
const { getJob, patchJob, trySetTeamBest } = require('../shared/redisStore');
const { WORK_DIR } = require('./config');
const { PlatformError } = require('./errors');
const { measureCapacity } = require('./phases/capacity');
const { checkCorrectness } = require('./phases/correctness');
const { prepareJobDir, compileSubmission } = require('./sandbox/compile');

const log = createLogger('Worker');
const MAX_ERROR_LENGTH = 2000;

async function fetchSource(storage, job_id) {
    try {
        return await storage.get(job_id);
    } catch (err) {
        throw new PlatformError(`Could not fetch the source: ${err.message}`);
    }
}

// Takes a submission through every step. Throws at the first one it fails.
async function judge(job_id, jobDir, { client, storage }) {
    const setStatus = (status) => patchJob(client, job_id, { status });

    prepareJobDir(jobDir, await fetchSource(storage, job_id));
    await compileSubmission({ job_id, jobDir });

    await setStatus('phase1_running');
    const phase1_metrics = await checkCorrectness({ job_id, jobDir, client });

    await setStatus('phase2_running');
    const capacity_metrics = await measureCapacity({ job_id, jobDir });

    return { phase1_metrics, capacity_metrics, score_metrics: computeScore(capacity_metrics) };
}

async function recordStart(client, job_id) {
    // Also clears what an earlier attempt left behind.
    await patchJob(client, job_id, {
        status: 'compiling',
        started_at: Date.now(),
        phase1_metrics: null,
        capacity_metrics: null,
    });
}

async function recordPass(client, { job_id, team }, result) {
    const now = Date.now();
    await trySetTeamBest(client, team, { team, best_job_id: job_id, best_score_at: now, ...result });
    await patchJob(client, job_id, { status: 'passed', finished_at: now, ...result });
    log.info(`${job_id} passed with score ${result.score_metrics.final_score}`);
}

async function recordFailure(client, { job_id }, message) {
    const { status } = await getJob(client, job_id);
    await patchJob(client, job_id, {
        status: 'failed',
        failed_during: status,
        finished_at: Date.now(),
        error: message.slice(0, MAX_ERROR_LENGTH),
    });
    log.info(`${job_id} failed: ${message}`);
}

// A submission that fails is a normal outcome and is recorded on the job.
// A PlatformError is thrown to the caller, which retries the job.
async function processJob(job, { client, storage }) {
    const { job_id, team } = job;
    const jobDir = path.join(WORK_DIR, job_id);
    log.info(`=== ${job_id} (${team}) ===`);

    await recordStart(client, job_id);
    try {
        const result = await judge(job_id, jobDir, { client, storage });
        await recordPass(client, job, result);
    } catch (err) {
        if (err instanceof PlatformError) throw err;
        await recordFailure(client, job, err.message);
    } finally {
        fs.rmSync(jobDir, { recursive: true, force: true });
    }
}

module.exports = { processJob };
