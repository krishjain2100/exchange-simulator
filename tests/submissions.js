// Reads a test engine as one source file, the way a contestant would upload it.
// Lines such as `#include "../../examples/L4.cpp"` are replaced by that file.
const fs = require('fs');
const path = require('path');

const ENGINE_INCLUDE = /^#include "(.+\.cpp)"$/gm;

function readSubmission(file) {
    const inline = (_line, included) => fs.readFileSync(path.resolve(path.dirname(file), included), 'utf8');
    return fs.readFileSync(file, 'utf8').replace(ENGINE_INCLUDE, inline);
}

module.exports = { readSubmission };
