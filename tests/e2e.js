// End-to-end check against a running stack:
//   node tests/e2e.js [http://localhost:3000] [only-this-case]
// Submits good and hostile engines and checks each verdict. Takes a while.
const path = require('path');
const { readSubmission } = require('./submissions');

const BASE = process.argv[2] || 'http://localhost:3000';
const ROOT = path.resolve(__dirname, '..');
const CASES = [
    { name: 'forger', file: 'tests/engines/forger.cpp', status: 'failed', error: /before the load started/ },
    { name: 'two-threads', file: 'tests/engines/two_threads.cpp', status: 'passed' },
    { name: 'look-ahead', file: 'tests/engines/look_ahead.cpp', status: 'passed' },
    { name: 'noop', file: 'tests/engines/noop.cpp', status: 'failed', error: /Wrong results: .*Trade count mismatch/ },
    { name: 'crash', file: 'tests/engines/crash.cpp', status: 'failed', error: /segmentation fault/ },
    { name: 'scribbler', file: 'tests/engines/scribbler.cpp', status: 'failed', error: /impossible results/ },
    { name: 'syntax', source: 'int main( {', status: 'failed', error: /^Compilation failed: .*error/ },
    { name: 'sandbagger', file: 'tests/engines/sandbagger.cpp', status: 'failed', error: /Wrong results under full load/ },
    { name: 'L5', file: 'examples/L5.cpp', status: 'passed' },
    { name: 'L4', file: 'examples/L4.cpp', status: 'passed' },
    { name: 'L2', file: 'examples/L2.cpp', status: 'passed' },
].filter((c) => !process.argv[3] || process.argv[3].split(',').includes(c.name));

async function submit({ name, file, source }) {
    const form = new FormData();
    form.append('team_name', `e2e-${name}`);
    form.append('code_file', new Blob([source ?? readSubmission(path.join(ROOT, file))]), `${name}.cpp`);
    const res = await (await fetch(`${BASE}/api/submit`, { method: 'POST', body: form })).json();
    if (!res.success) throw new Error(`${name}: ${res.message}`);
    return res.job_id;
}

function describeScore({ score_metrics, capacity_metrics: capacity }) {
    return `score ${score_metrics.final_score} | ${capacity.capacity_ops} orders/s (spread ${capacity.spread_percent}%)`
        + ` | p99 ${capacity.p99} ns`;
}

async function main() {
    const pending = new Map();
    for (const c of CASES) pending.set(await submit(c), c);

    let failures = 0;
    while (pending.size) {
        await new Promise((r) => setTimeout(r, 2000));
        for (const job of await (await fetch(`${BASE}/api/jobs`)).json()) {
            const c = pending.get(job.job_id);
            if (!c || !['passed', 'failed'].includes(job.status)) continue;
            pending.delete(job.job_id);
            const ok = job.status === c.status && (!c.error || c.error.test(job.error));
            if (!ok) failures += 1;
            const seconds = Math.round((job.finished_at - job.started_at) / 1000);
            console.log(`${ok ? 'ok  ' : 'FAIL'} ${c.name}: ${job.status} in ${seconds}s | ${job.error?.slice(0, 200) ?? describeScore(job)}`);
        }
    }
    process.exit(failures ? 1 : 0);
}

main().catch((err) => { console.error(err.message); process.exit(1); });
