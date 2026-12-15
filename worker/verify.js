const { runChild } = require('./runChild');
const { PlatformError } = require('./errors');
const { VERIFIER_BINARY } = require('./config');

const WRONG_RESULTS_EXIT_CODE = 1;

async function verify(dir, expectedOrders, failurePrefix) {
    try {
        await runChild(VERIFIER_BINARY, [dir, expectedOrders]);
    } catch (err) {
        if (err.exitCode === WRONG_RESULTS_EXIT_CODE) {
            throw new Error(`${failurePrefix}: ${err.message}`);
        }
        throw new PlatformError(`Verifier failed: ${err.message}`);
    }
}

module.exports = { verify };
