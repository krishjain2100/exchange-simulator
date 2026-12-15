// Generates the Phase 2 order files. Existing files are kept unless --force.
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const {
    BENCHMARK_BASELINE_OPS,
    BENCHMARK_LEVELS_DIR,
    BENCHMARK_LEVEL_TOTAL_MS,
    BENCHMARK_MAX_LEVEL,
    CAPACITY_FILE,
    CAPACITY_ORDERS,
    levelFilePath,
} = require('../shared/benchmarkConfig');

const GENERATOR = path.resolve(__dirname, '../build/generate_orders');
const ORDER_BYTES = 32;
const LEVEL_SECONDS = BENCHMARK_LEVEL_TOTAL_MS / 1000;

function isComplete(file) {
    if (!fs.existsSync(file)) return false;
    const { size } = fs.statSync(file);
    return size > 0 && size % ORDER_BYTES === 0;
}

function generate(file, generatorArgs) {
    // Write to a temporary name so an interrupted run leaves no half-made file.
    const partial = `${file}.partial`;
    const { status } = spawnSync(GENERATOR, [partial, ...generatorArgs.map(String)], { stdio: 'inherit' });
    if (status !== 0) throw new Error(`Could not generate ${path.basename(file)}`);
    fs.renameSync(partial, file);
}

function orderFiles() {
    const files = [{
        file: CAPACITY_FILE,
        args: [1, CAPACITY_ORDERS, 1, 1, '--deep-book'],
    }];
    for (let level = 1; level <= BENCHMARK_MAX_LEVEL; level++) {
        files.push({
            file: levelFilePath(level),
            args: [level, BENCHMARK_BASELINE_OPS, LEVEL_SECONDS, 1],
        });
    }
    return files;
}

const force = process.argv.includes('--force');
fs.mkdirSync(BENCHMARK_LEVELS_DIR, { recursive: true });
const missing = orderFiles().filter(({ file }) => force || !isComplete(file));
for (const { file, args } of missing) generate(file, args);
console.log(`[OrderFiles] ${missing.length} generated, the rest already present`);
