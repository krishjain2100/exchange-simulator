// Runs a submission in two containers:
//
//   wrapper  trusted. Owns the port, the clock, the order log and results/.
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
    clear_timeout: 'Engine did not finish Clear() in time',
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
        this.probeId = 1;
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

    async startWrapper() {
        const network = [];
        if (config.DOCKER_NET) {
            network.push('--network', config.DOCKER_NET);
        } else {
            this.host = '127.0.0.1';
            this.port = await getPort();
            network.push('-p', `127.0.0.1:${this.port}:${WRAPPER_PORT}`);
        }

        this.wrapper = startContainer(this.wrapperName, [
            ...network,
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

        if (config.DOCKER_NET) {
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

        const isListening = await waitUntil(
            [this.wrapper, this.engine],
            () => this.hasLogged('[Wrapper] Probe 1 listening'),
            config.SANDBOX_START_TIMEOUT_MS,
            () => this.wrapper.exit || this.engine.exit,
        );
        if (isListening) return;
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

    hasProbeEnded() {
        return this.hasLogged(`[Wrapper] Probe ${this.probeId} finished`) || this.wrapper.exit !== null;
    }

    hasReceivedLoad() {
        return this.hasLogged(`[Wrapper] Load complete for probe ${this.probeId}\n`);
    }

    waitProbeFinished(timeoutMs) {
        return this.waitForLog(`[Wrapper] Probe ${this.probeId} finished`, timeoutMs);
    }

    // The wrapper clears the engine between probes, then listens again.
    async nextProbe() {
        this.probeId += 1;
        if (!await this.waitForLog(`[Wrapper] Probe ${this.probeId} listening`, config.PROBE_FINISH_TIMEOUT_MS)) {
            throw new Error(await this.describeFailure('clear_timeout'));
        }
    }

    readMetrics() {
        const file = path.join(this.resultsDir, `probe_${this.probeId}_metrics.txt`);
        const metrics = parseEngineCsv(fs.readFileSync(file, 'utf8'));
        if (!metrics) throw new PlatformError(`Probe ${this.probeId} wrote unreadable metrics`);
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
