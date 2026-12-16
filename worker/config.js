const path = require('path');

// Where scripts/build_native.sh puts its output.
const BUILD_DIR = path.resolve(__dirname, '../build');

const intEnv = (name, fallback) => {
    const value = Number.parseInt(process.env[name] ?? '', 10);
    return value > 0 ? value : fallback;
};

module.exports = {
    WORK_DIR: path.resolve(__dirname, '../data/jobs'),
    CAPACITY_LOAD_BINARY: process.env.CAPACITY_LOAD_BINARY || path.join(BUILD_DIR, 'capacity_load'),
    VERIFIER_BINARY: process.env.VERIFIER_BINARY || path.join(BUILD_DIR, 'verifier'),

    SANDBOX_IMAGE: process.env.SANDBOX_IMAGE || 'hft-sandbox',
    // Network the wrapper joins when the worker itself runs in a container.
    // Contestant containers never get a network.
    DOCKER_NET: process.env.DOCKER_NET || '',

    // Different users, so neither container can touch the other's files.
    WRAPPER_USER: '10002:10002',
    ENGINE_USER: '10001:10001',

    WRAPPER_CPUS: 2,
    WRAPPER_MEMORY_MB: 2048,
    ENGINE_CPUS: 2,
    ENGINE_MEMORY_MB: 4096,
    // Optional core pinning, e.g. WRAPPER_CPUSET=2,3 ENGINE_CPUSET=4,5
    WRAPPER_CPUSET: process.env.WRAPPER_CPUSET || '',
    ENGINE_CPUSET: process.env.ENGINE_CPUSET || '',

    COMPILE_TIMEOUT_MS: 120_000,
    SANDBOX_START_TIMEOUT_MS: 90_000,
    SANDBOX_HARD_LIMIT_MS: 900_000,

    FLEET_BOTS: intEnv('FLEET_BOTS', 1020),
    FLEET_SHARDS: intEnv('FLEET_SHARDS', 1),
    FLEET_TIMEOUT_MS: 60_000,
    CAPACITY_ORDERS: 3_000_000,
    // Runs stop early once the best few agree.
    CAPACITY_MIN_RUNS: 5,
    CAPACITY_MAX_RUNS: 12,
    PHASE1_DRAIN_TIMEOUT_MS: 120_000,
    PROBE_FINISH_TIMEOUT_MS: 30_000,
};
