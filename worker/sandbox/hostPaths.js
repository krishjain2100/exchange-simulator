// Translates worker paths to host paths.
//
// When the worker itself runs in a container, `docker run -v` still resolves
// paths on the host, so ask Docker where our own mounts come from.
const { execFile } = require('child_process');
const fs = require('fs');
const os = require('os');
const { promisify } = require('util');
const { PlatformError } = require('../errors');

const execFileAsync = promisify(execFile);

let mountsPromise;
function ownMounts() {
    mountsPromise ??= fs.existsSync('/.dockerenv')
        ? execFileAsync('docker', ['inspect', '-f', '{{json .Mounts}}', os.hostname()])
            .then(({ stdout }) => JSON.parse(stdout))
        : Promise.resolve(null);
    return mountsPromise;
}

function translatePath(containerPath, mounts) {
    if (!mounts) return containerPath;
    const mount = mounts
        .filter((m) => containerPath === m.Destination || containerPath.startsWith(`${m.Destination}/`))
        .sort((a, b) => b.Destination.length - a.Destination.length)[0];
    if (!mount) throw new PlatformError(`${containerPath} is not on a host mount`);
    return mount.Source + containerPath.slice(mount.Destination.length);
}

const toHostPath = async (p) => translatePath(p, await ownMounts());

module.exports = { toHostPath, translatePath };
