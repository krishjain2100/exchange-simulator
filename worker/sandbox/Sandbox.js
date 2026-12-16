// Runs a submission in two containers:
//
//   wrapper  trusted. Owns the orders, the clock and results/. Only has a
//            network in the correctness phase, where bots send the orders.
//   engine   contestant code. No network, no results, read-only, not root.
//
// They share only an IPC namespace, for the shared-memory order channel.
const fs = require('fs');
const path = require('path');
const getPort = require('get-port');
const createLogger = require('../../shared/logger');
const { parseEngineCsv } = require('../../shared/jobMetrics');
const { PlatformError } = require('../errors');
const config = require('../config');
const {
    startContainer, removeContainer, waitUntil, resourceLimits, isDockerFailure, containerIp,
} = require('./containers');
const { toHostPath } = require('./hostPaths');

const log = createLogger('Sandbox');
const WRAPPER_PORT = 8080;

const FAILURE_MESSAGES = {
    queue_overflow: 'Engine fell too far behind the correctness load',
    sla_breach: 'Engine took more than 1s on a single order',
    clear_failed: 'Engine did not finish Clear()',
    run_timeout: `Engine is too slow: a capacity run took more than ${config.CAPACITY_RUN_TIMEOUT_MS / 1000}s`,
    protocol_violation: 'Engine reported impossible results (for example, more fills than the order quantity)',
};

const EXIT_SIGNALS = {
    132: 'illegal instruction',
    134: 'aborted',
    136: 'arithmetic error',
    137: 'killed, likely out of memory',
    139: 'segmentation fault',
};

function describeEngineExit(exit) {
    if (!exit) return null;
    return `Engine exited during the run (${EXIT_SIGNALS[exit.code] || `code ${exit.code}`})`;
}

class Sandbox {
    constructor({ job_id, jobDir, mode }) {
        this.resultsDir = path.join(jobDir, 'results');
        this.buildDir = path.join(jobDir, 'build');
        this.mode = mode;
        this.wrapperName = `hft-${job_id}-${mode}-wrapper`;
        this.engineName = `hft-${job_id}-${mode}-engine`;
        // Correctness is a single run that starts by itself. Capacity runs are
        // started one at a time.
        this.run = mode === 'capacity' ? 0 : 1;
    }

    // Starts a sandbox, passes it to `run`, and always stops it again.
    static async use(options, run) {
        const sandbox = new Sandbox(options);
        try {
            await sandbox.start();
            return await run(sandbox);
        } finally {
            await sandbox.stop();
        }
    }

    async start() {
        await Promise.all([removeContainer(this.wrapperName), removeContainer(this.engineName)]);
        this.hardTimer = setTimeout(() => {
            log.warn(`${this.mode} exceeded ${config.SANDBOX_HARD_LIMIT_MS / 1000}s, stopping`);
            this.stop();
        }, config.SANDBOX_HARD_LIMIT_MS);

        await this.startWrapper();
        await this.startEngine();
    }

    async networkOptions() {
        if (this.mode === 'capacity') return ['--network', 'none'];
        if (config.DOCKER_NET) return ['--network', config.DOCKER_NET];
        this.host = '127.0.0.1';
        this.port = await getPort();
        return ['-p', `127.0.0.1:${this.port}:${WRAPPER_PORT}`];
    }

    async startWrapper() {
        this.wrapper = startContainer(this.wrapperName, [
            '--interactive', // Capacity runs are requested over stdin.
            ...await this.networkOptions(),
            '--user', config.WRAPPER_USER,
            '--ipc', 'shareable',
            ...resourceLimits(config.WRAPPER_CPUS, config.WRAPPER_MEMORY_MB, config.WRAPPER_CPUSET),
            '-e', `HFT_RUN_MODE=${this.mode}`,
            '-v', `${await toHostPath(this.resultsDir)}:/results`,
            '-w', '/results',
            config.SANDBOX_IMAGE, '/opt/hft/wrapper',
        ]);
        if (!await this.waitForLog('[Wrapper] Channel ready', config.SANDBOX_START_TIMEOUT_MS)) {
            throw new PlatformError(`Wrapper did not start: ${this.wrapper.output.slice(-500)}`);
        }

        if (this.mode === 'correctness' && config.DOCKER_NET) {
            this.host = await containerIp(this.wrapperName, config.DOCKER_NET);
            this.port = WRAPPER_PORT;
        }
    }

    async startEngine() {
        this.engine = startContainer(this.engineName, [
            '--init', // As PID 1 the engine would ignore some fatal signals.
            '--network', 'none',
            '--user', config.ENGINE_USER,
            '--ipc', `container:${this.wrapperName}`,
            ...resourceLimits(config.ENGINE_CPUS, config.ENGINE_MEMORY_MB, config.ENGINE_CPUSET),
            '--pids-limit', '64',
            '--tmpfs', '/tmp:size=64m',
            '-v', `${await toHostPath(this.buildDir)}:/build:ro`,
            '-w', '/tmp',
            config.SANDBOX_IMAGE, '/build/engine',
        ]);

        const isReady = await waitUntil(
            [this.wrapper, this.engine],
            () => this.hasLogged('[Wrapper] Ready'),
            config.SANDBOX_START_TIMEOUT_MS,
            () => this.wrapper.exit || this.engine.exit,
        );
        if (isReady) return;
        if (isDockerFailure(this.engine.exit)) {
            throw new PlatformError(`Engine container failed: ${this.engine.output.slice(-500)}`);
        }
        if (this.engine.exit) {
            throw new Error(`${describeEngineExit(this.engine.exit)}, before the load started`);
        }
        throw new Error('Engine did not finish Init() in time');
    }

    hasLogged(text) {
        return this.wrapper.output.includes(text);
    }

    waitForLog(text, timeoutMs) {
        return waitUntil([this.wrapper], () => this.hasLogged(text), timeoutMs, () => this.wrapper.exit);
    }

    // Asks the wrapper to generate this many orders and time the engine on them.
    startCapacityRun(orderCount) {
        this.run += 1;
        this.wrapper.stdin.write(`${orderCount}\n`);
    }

    hasRunEnded() {
        return this.hasLogged(`[Wrapper] Run ${this.run} finished`) || this.wrapper.exit !== null;
    }

    waitRunFinished(timeoutMs) {
        return this.waitForLog(`[Wrapper] Run ${this.run} finished`, timeoutMs);
    }

    readMetrics() {
        const metrics = parseEngineCsv(fs.readFileSync(path.join(this.resultsDir, 'metrics.txt'), 'utf8'));
        if (!metrics) throw new PlatformError(`Run ${this.run} wrote unreadable metrics`);
        return metrics;
    }

    async assertFinishedCleanly({ shutdown_reason: reason }) {
        if (reason !== 'graceful') throw new Error(await this.describeFailure(reason));
    }

    // A crashed engine looks like a timeout to the wrapper, so check whether
    // the process is still alive before blaming slowness.
    async describeFailure(reason) {
        await waitUntil([this.engine], () => this.engine.exit, 1000);
        return describeEngineExit(this.engine.exit) ?? FAILURE_MESSAGES[reason] ?? reason;
    }

    async stop() {
        clearTimeout(this.hardTimer);
        await Promise.all([removeContainer(this.engineName), removeContainer(this.wrapperName)]);
    }
}

module.exports = { Sandbox };
