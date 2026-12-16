const fs = require('fs');
const path = require('path');
const { PlatformError } = require('../errors');
const config = require('../config');
const { startContainer, removeContainer, waitUntil, resourceLimits, isDockerFailure } = require('./containers');
const { toHostPath } = require('./hostPaths');

const MAX_OUTPUT_FILE_BYTES = 256 * 1024 * 1024;

function prepareJobDir(jobDir, source) {
    fs.rmSync(jobDir, { recursive: true, force: true });
    for (const dir of ['submission', 'build', 'results']) {
        fs.mkdirSync(path.join(jobDir, dir), { recursive: true });
    }
    fs.writeFileSync(path.join(jobDir, 'submission', 'submission.cpp'), source);
    // The containers run as their own unprivileged users.
    fs.chmodSync(path.join(jobDir, 'build'), 0o777);
    fs.chmodSync(path.join(jobDir, 'results'), 0o777);
}

function compileErrorMessage(output) {
    const lines = output.split('\n').map((l) => l.trim()).filter(Boolean);
    const relevant = lines.filter((l) => /error|undefined reference/i.test(l));
    return `Compilation failed: ${(relevant.length ? relevant : lines).slice(0, 5).join(' | ') || 'no output'}`;
}

// Untrusted too: a submission controls its #includes and templates.
async function compileSubmission({ job_id, jobDir }) {
    const name = `hft-${job_id}-compile`;
    await removeContainer(name);
    const proc = startContainer(name, [
        '--network', 'none',
        '--user', config.ENGINE_USER,
        ...resourceLimits(2, 2048),
        '--pids-limit', '64',
        '--ulimit', `fsize=${MAX_OUTPUT_FILE_BYTES}`,
        '--tmpfs', '/tmp:size=512m',
        '-v', `${await toHostPath(path.join(jobDir, 'submission'))}:/submission:ro`,
        '-v', `${await toHostPath(path.join(jobDir, 'build'))}:/build`,
        config.SANDBOX_IMAGE, '/opt/hft/compile.sh',
    ]);
    const finished = await waitUntil([proc], () => proc.exit, config.COMPILE_TIMEOUT_MS);
    if (!finished) {
        await removeContainer(name);
        throw new Error(`Compilation exceeded ${config.COMPILE_TIMEOUT_MS / 1000}s`);
    }
    if (isDockerFailure(proc.exit)) {
        throw new PlatformError(`Compiler container failed: ${proc.exit.error || proc.output.slice(-500)}`);
    }
    if (proc.exit.code !== 0) throw new Error(compileErrorMessage(proc.output));
}

module.exports = { prepareJobDir, compileSubmission, compileErrorMessage };
