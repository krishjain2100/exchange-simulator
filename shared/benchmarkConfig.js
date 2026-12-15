const path = require('path');

const BENCHMARK_BASELINE_OPS = 20000;
const BENCHMARK_COARSE_LEVELS = [4, 8, 12, 16, 20, 24, 28, 32];
const BENCHMARK_LEVELS_DIR = path.resolve(__dirname, '../data/levels');
const BENCHMARK_MAX_LEVEL = 32;
const BENCHMARK_LEVEL_TOTAL_MS = 10000;
const BENCHMARK_ATTEMPTS = 3;
const BENCHMARK_REQUIRED_PASSES = 2;

// The capacity test runs the engine flat out through one deep-book order file.
const CAPACITY_ORDERS = 3_000_000;
const CAPACITY_RUNS = 5;

// Health limits, passed to the trusted wrapper. It samples every 1,000th order
// and fails the level after DEBOUNCE bad samples in a row.
const BENCHMARK_FAILURE_QUEUE_DEPTH = 3000;
const BENCHMARK_FAILURE_PROCESS_TIME_NS = 5000;
const BENCHMARK_FAILURE_DEBOUNCE = 3;

// A level only counts if the load generator delivered this share of its target.
const BENCHMARK_MIN_THROUGHPUT_FRACTION = 0.9;

const CAPACITY_FILE = path.join(BENCHMARK_LEVELS_DIR, 'capacity.bin');

function targetOpsForMultiplier(mult) {
    return Math.round(BENCHMARK_BASELINE_OPS * mult);
}

function levelFilename(mult) {
    return `nasdaq_${mult}x.bin`;
}

function levelFilePath(mult) {
    return path.join(BENCHMARK_LEVELS_DIR, levelFilename(mult));
}

module.exports = {
    BENCHMARK_BASELINE_OPS,
    BENCHMARK_COARSE_LEVELS,
    BENCHMARK_LEVELS_DIR,
    BENCHMARK_MAX_LEVEL,
    BENCHMARK_LEVEL_TOTAL_MS,
    BENCHMARK_ATTEMPTS,
    BENCHMARK_REQUIRED_PASSES,
    CAPACITY_ORDERS,
    CAPACITY_FILE,
    CAPACITY_RUNS,
    BENCHMARK_FAILURE_QUEUE_DEPTH,
    BENCHMARK_FAILURE_PROCESS_TIME_NS,
    BENCHMARK_FAILURE_DEBOUNCE,
    BENCHMARK_MIN_THROUGHPUT_FRACTION,
    targetOpsForMultiplier,
    levelFilename,
    levelFilePath,
};
