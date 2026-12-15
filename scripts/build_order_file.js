// Generates the order file for the capacity test. An existing file is kept unless --force.
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { CAPACITY_FILE, CAPACITY_ORDERS } = require('../shared/capacityConfig');

const GENERATOR = path.resolve(__dirname, '../build/generate_orders');
const ORDER_BYTES = 32;

function isComplete(file) {
    return fs.existsSync(file) && fs.statSync(file).size === CAPACITY_ORDERS * ORDER_BYTES;
}

function generate(file) {
    fs.mkdirSync(path.dirname(file), { recursive: true });
    // Write to a temporary name so an interrupted run leaves no half-made file.
    const partial = `${file}.partial`;
    const { status } = spawnSync(GENERATOR, [partial, String(CAPACITY_ORDERS)], { stdio: 'inherit' });
    if (status !== 0) throw new Error(`Could not generate ${path.basename(file)}`);
    fs.renameSync(partial, file);
}

if (process.argv.includes('--force') || !isComplete(CAPACITY_FILE)) {
    generate(CAPACITY_FILE);
} else {
    console.log('[OrderFile] Already present');
}
