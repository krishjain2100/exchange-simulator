// Starting, watching and removing locked-down Docker containers.
const { spawn, spawnSync, execFile } = require('child_process');
const { promisify } = require('util');

const execFileAsync = promisify(execFile);
const OUTPUT_LIMIT = 64 * 1024;
const activeContainers = new Set();

const LOCKDOWN = [
    '--rm', '--read-only', '--cap-drop', 'ALL',
    '--security-opt', 'no-new-privileges', '--log-driver', 'none',
];

const resourceLimits = (cpus, memoryMb, cpuset) => [
    '--cpus', String(cpus),
    '--memory', `${memoryMb}m`,
    '--memory-swap', `${memoryMb}m`,
    ...(cpuset ? ['--cpuset-cpus', cpuset] : []),
];

async function removeContainer(name) {
    await execFileAsync('docker', ['rm', '-f', name]).catch(() => { });
    activeContainers.delete(name);
}

// Blocks the event loop on purpose: nothing may react to the containers dying.
function removeAllContainersSync() {
    if (activeContainers.size) {
        spawnSync('docker', ['rm', '-f', ...activeContainers], { stdio: 'ignore', timeout: 20_000 });
    }
}

function startContainer(name, args) {
    activeContainers.add(name);
    const child = spawn('docker', ['run', '--name', name, ...LOCKDOWN, ...args]);
    const proc = { name, output: '', exit: null, onChange: new Set(), stdin: child.stdin };
    const notify = () => { for (const fn of [...proc.onChange]) fn(); };
    const collect = (d) => {
        // Contestants control what their container prints; keep only the tail.
        proc.output = (proc.output + d).slice(-OUTPUT_LIMIT);
        notify();
    };
    child.stdout.on('data', collect);
    child.stderr.on('data', collect);
    const finish = (exit) => {
        proc.exit ??= exit;
        activeContainers.delete(name);
        notify();
    };
    child.stdin.on('error', () => { }); // The container is gone; `exit` says why.
    child.on('error', (err) => finish({ code: -1, error: err.message }));
    child.on('close', (code) => finish({ code }));
    return proc;
}

// Resolves once `done()` is truthy; resolves to false if `gaveUp()` or timeout.
function waitUntil(procs, done, timeoutMs, gaveUp = () => false) {
    return new Promise((resolve) => {
        const finish = (value) => {
            clearTimeout(timer);
            for (const p of procs) p.onChange.delete(check);
            resolve(value);
        };
        const check = () => {
            if (done()) finish(true);
            else if (gaveUp()) finish(false);
        };
        const timer = setTimeout(() => finish(false), timeoutMs);
        for (const p of procs) p.onChange.add(check);
        check();
    });
}

// 125: docker itself failed, 126/127: the command could not be run.
const DOCKER_FAILURE_CODES = [-1, 125, 126, 127];
const isDockerFailure = (exit) => DOCKER_FAILURE_CODES.includes(exit?.code);

async function containerIp(name, network) {
    const { stdout } = await execFileAsync('docker', [
        'inspect', '-f', `{{(index .NetworkSettings.Networks "${network}").IPAddress}}`, name,
    ]);
    return stdout.trim();
}

module.exports = {
    startContainer, removeContainer, removeAllContainersSync, waitUntil,
    resourceLimits, isDockerFailure, containerIp,
};
