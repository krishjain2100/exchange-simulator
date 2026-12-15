const fs = require('fs');
const path = require('path');
const createLogger = require('../shared/logger');
const { computeScore } = require('../shared/jobMetrics');
const { getJob, patchJob, trySetTeamBest } = require('../shared/redisStore');
const { WORK_DIR } = require('./config');
const { PlatformError } = require('./errors');
const { measureCapacity } = require('./phases/capacity');
const { checkCorrectness } = require('./phases/correctness');
const { measureSustainedLoad } = require('./phases/steadyLoad');
const { prepareJobDir, compileSubmission } = require('./sandbox/compile');
const { Sandbox } = require('./sandbox/Sandbox');

const log = createLogger('Worker');

async function fetchSource(storage, job_id, jobDir) {
    try {
        fs.writeFileSync(path.join(jobDir, 'submission', 'submission.cpp'), await storage.get(job_id));
    } catch (err) {
        throw new PlatformError(`Could not fetch the source: ${err.message}`);
    }
}

async function withSandbox(options, run) {
    const sandbox = new Sandbox(options);
    try {
        await sandbox.start();
        return await run(sandbox);
    } finally {
        await sandbox.stop();
    }
}

async function judge(job, { client, storage }, jobDir) {
    const { job_id } = job;
    const context = { client, job_id };
    const setStatus = (status) => patchJob(client, job_id, { status });

    prepareJobDir(jobDir);
    await fetchSource(storage, job_id, jobDir);
    await compileSubmission({ job_id, jobDir });

    await setStatus('phase1_running');
    const phase1_metrics = await withSandbox({ job_id, jobDir, mode: 'correctness' },
        (sandbox) => checkCorrectness(sandbox, context));

    await setStatus('phase2_running (capacity)');
    const capacity_metrics = await withSandbox({ job_id, jobDir, mode: 'capacity' }, measureCapacity);
    await patchJob(client, job_id, { capacity_metrics });

    await setStatus('phase2_running');
    const phase2_metrics = await withSandbox({ job_id, jobDir, mode: 'benchmark' },
        (sandbox) => measureSustainedLoad(sandbox, context));

    return { score_metrics: computeScore(capacity_metrics), phase1_metrics, capacity_metrics, phase2_metrics };
}

// A submission that fails is a normal outcome and is recorded on the job.
// A PlatformError is thrown to the caller, which retries the job.
async function processJob(job, { client, storage }) {
    const { job_id, team } = job;
    const jobDir = path.join(WORK_DIR, job_id);
    log.info(`=== ${job_id} (${team}) ===`);

    await patchJob(client, job_id, {
        status: 'compiling', started_at: Date.now(),
        error: null, failed_during: null, phase1_metrics: null, capacity_metrics: null, phase2_metrics: null,
    });
    try {
        const result = await judge(job, { client, storage }, jobDir);
        await trySetTeamBest(client, team, { team, best_job_id: job_id, best_score_at: Date.now(), ...result });
        await patchJob(client, job_id, { status: 'passed', finished_at: Date.now(), ...result });
        log.info(`${job_id} passed with score ${result.score_metrics.final_score}`);
    } catch (err) {
        if (err instanceof PlatformError) throw err;
        log.info(`${job_id} failed: ${err.message}`);
        const { status: failed_during } = await getJob(client, job_id);
        await patchJob(client, job_id, {
            status: 'failed', failed_during, finished_at: Date.now(), error: err.message.slice(0, 2000),
        });
    } finally {
        fs.rmSync(jobDir, { recursive: true, force: true });
    }
}

module.exports = { processJob };
