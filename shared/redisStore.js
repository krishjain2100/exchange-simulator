const { QUEUE } = require('./jobQueue');

// Bump when a change makes old scores incomparable with new ones. Each version
// has its own leaderboard; older ones stay in Redis untouched.
// v2: engines run in their own process, and the score uses the capacity test.
// v3: scores leave out most of the judge's own time, and every run has new orders.
// v4: more realistic capacity orders: moving prices, bunched levels, recent cancels.
// v5: the judge adds less time per order, and one run sets both speed and p99.
const SCORING_VERSION = 5;
const TEAMS_SET = `hackathon:v${SCORING_VERSION}:teams`;
const JOBS_LIST = 'hackathon:jobs';
const JOB_SEQ_KEY = 'hackathon:job_seq';

function jobKey(jobId) {
    return `job:${jobId}`;
}

function teamBestKey(team) {
    return `team_best:v${SCORING_VERSION}:${team}`;
}

async function readJson(client, key) {
    const raw = await client.get(key);
    if (!raw) return null;
    return JSON.parse(raw);
}

async function writeJson(client, key, value) {
    await client.set(key, JSON.stringify(value));
}

async function patchJob(client, jobId, patch) {
    const key = jobKey(jobId);
    const current = await readJson(client, key);
    if (!current) {
        throw new Error(`Job ${jobId} not found`);
    }
    await writeJson(client, key, { ...current, ...patch });
}

async function getJob(client, jobId) {
    return readJson(client, jobKey(jobId));
}

// Compare and write in one step: two workers may finish runs for the same team.
const SET_IF_BETTER = `
local current = redis.call('GET', KEYS[1])
if current and cjson.decode(current).score_metrics.final_score >= tonumber(ARGV[2]) then
  return 0
end
redis.call('SET', KEYS[1], ARGV[1])
redis.call('SADD', KEYS[2], ARGV[3])
return 1`;

async function trySetTeamBest(client, team, bestRun) {
    const updated = await client.eval(SET_IF_BETTER, {
        keys: [teamBestKey(team), TEAMS_SET],
        arguments: [JSON.stringify(bestRun), String(bestRun.score_metrics.final_score), team],
    });
    return updated === 1;
}

async function fetchLeaderboard(client) {
    const teams = await client.sMembers(TEAMS_SET);
    const entries = await Promise.all(teams.map((team) => readJson(client, teamBestKey(team))));
    return entries.filter(Boolean).sort(
        (a, b) => b.score_metrics.final_score - a.score_metrics.final_score
    );
}

// The record must exist before a worker can see the job.
async function submitJob(client, job) {
    await client.multi()
        .set(jobKey(job.job_id), JSON.stringify({ ...job, status: 'queued', created_at: Date.now() }))
        .lPush(JOBS_LIST, job.job_id)
        .lPush(QUEUE, JSON.stringify(job))
        .exec();
}

async function nextJobId(client) {
    const seq = await client.incr(JOB_SEQ_KEY);
    return `job_${seq}`;
}

async function connectRedisWithRetry(client, { label = 'Redis', maxRetries = 3, delayMs = 5000 } = {}) {
    // Without a listener node-redis turns any dropped connection into a crash.
    client.on('error', (err) => console.error(`[${label}] Redis error:`, err.message));
    for (let attempt = 1; attempt <= maxRetries; attempt++) {
        try {
            await client.connect();
            console.log(`[${label}] Redis connected`);
            return;
        } catch (err) {
            if (attempt < maxRetries) {
                await new Promise((r) => setTimeout(r, delayMs));
            } else {
                throw new Error(`[${label}] Redis connection attempt ${attempt} failed: ${String(err)}`);
            }
        }
    }
}

module.exports = {
    TEAMS_SET,
    JOB_SEQ_KEY,
    jobKey,
    teamBestKey,
    readJson,
    writeJson,
    patchJob,
    getJob,
    nextJobId,
    submitJob,
    JOBS_LIST,
    trySetTeamBest,
    fetchLeaderboard,
    connectRedisWithRetry,
};
