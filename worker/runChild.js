const { spawn } = require('child_process');
const path = require('path');

// Runs to completion and returns stdout. A failure carries the child's stderr.
function runChild(binary, args) {
    return new Promise((resolve, reject) => {
        const child = spawn(binary, args.map(String));
        let stdout = '';
        let stderr = '';
        child.stdout.on('data', (d) => { stdout += d; });
        child.stderr.on('data', (d) => { stderr += d; });
        child.on('error', reject);
        child.on('close', (code, signal) => {
            if (code === 0) return resolve(stdout);
            const detail = stderr.split('\n').map((l) => l.trim()).filter(Boolean).join(' ');
            const err = new Error(detail || `${path.basename(binary)} exited with ${signal || `code ${code}`}`);
            err.exitCode = code;
            err.stdout = stdout;
            reject(err);
        });
    });
}

module.exports = { runChild };
