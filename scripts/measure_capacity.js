// Scores engines with the real capacity test, several rounds each, to show how
// repeatable the results are. Nothing is submitted. Keep the machine idle.
//
//   node scripts/measure_capacity.js <rounds> <engine.cpp>...
const fs = require('fs');
const path = require('path');
const { computeScore } = require('../shared/jobMetrics');
const { readSubmission } = require('../tests/submissions');
const { WORK_DIR } = require('../worker/config');
const { measureCapacity } = require('../worker/phases/capacity');
const { prepareJobDir, compileSubmission } = require('../worker/sandbox/compile');

async function scoreOnce(engine) {
    const job_id = `measure-${process.pid}`;
    const jobDir = path.join(WORK_DIR, job_id);
    try {
        prepareJobDir(jobDir, readSubmission(engine));
        await compileSubmission({ job_id, jobDir });
        const capacity = await measureCapacity({ job_id, jobDir });
        return { ...capacity, score: computeScore(capacity).final_score };
    } finally {
        fs.rmSync(jobDir, { recursive: true, force: true });
    }
}

function summarize(results) {
    const scores = results.map((result) => result.score);
    const average = (field) => results.reduce((sum, result) => sum + result[field], 0) / results.length;
    const range = Math.max(...scores) - Math.min(...scores);
    return {
        'ns per order': Math.round(1e9 / average('capacity_ops')),
        'p99 ns': Math.round(average('p99')),
        score: Math.round(average('score')),
        'score range': `${(100 * range / average('score')).toFixed(1)}%`,
    };
}

async function main() {
    const [rounds, ...engines] = process.argv.slice(2);
    const results = new Map(engines.map((engine) => [engine, []]));
    // Taking turns spreads slow drift, such as heat, over every engine.
    for (let round = 1; round <= Number(rounds); round++) {
        for (const engine of engines) results.get(engine).push(await scoreOnce(engine));
    }

    const table = {};
    for (const [engine, rows] of results) table[path.basename(engine)] = summarize(rows);
    console.table(table);
}

main().catch((err) => {
    console.error(err.message);
    process.exit(1);
});
