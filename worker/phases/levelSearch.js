const createLogger = require('../../shared/logger');
const { BENCHMARK_COARSE_LEVELS, BENCHMARK_ATTEMPTS, BENCHMARK_REQUIRED_PASSES } = require('../config');

const log = createLogger('Worker');

// A level counts only if most attempts pass. Accepting any single pass would
// reward luck, and accepting none after one failure would punish a noisy host.
async function testLevel(level, probe) {
    const maxFailures = BENCHMARK_ATTEMPTS - BENCHMARK_REQUIRED_PASSES;
    const passes = [];
    const failures = [];

    while (passes.length < BENCHMARK_REQUIRED_PASSES && failures.length <= maxFailures) {
        const attempt = passes.length + failures.length + 1;
        const result = await probe(level, attempt);
        log.info(`${level}x attempt ${attempt}: ${result.passed ? 'PASS' : `FAIL (${result.fail_reason})`}`);

        (result.passed ? passes : failures).push(result);
        if (result.engineLost) break;
    }

    const sustained = passes.length >= BENCHMARK_REQUIRED_PASSES;
    return { sustained, result: sustained ? passes.at(-1) : failures.at(-1) };
}

// Finds the highest sustained level: big steps until one fails, then every
// level in the gap. Returns the peak result and the failure that ended the search.
async function findSustainedLevel(probe) {
    let peak = null;
    let failure = null;

    const climb = async (levels) => {
        for (const level of levels) {
            const { sustained, result } = await testLevel(level, probe);
            if (!sustained) {
                failure = result;
                return level;
            }
            peak = result;
        }
        return null;
    };

    const failedLevel = await climb(BENCHMARK_COARSE_LEVELS);
    if (failedLevel !== null && !failure.engineLost) {
        const lowest = (peak?.level ?? 0) + 1;
        const gap = Array.from({ length: failedLevel - lowest }, (_, i) => lowest + i);
        await climb(gap);
    }
    return { peak, failure };
}

module.exports = { findSustainedLevel };
