// Runs the real wrapper, engine and verifier as native processes.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('fs');
const net = require('net');
const os = require('os');
const path = require('path');
const { spawn, execFileSync } = require('child_process');
const { buildPoisonPillBuffer } = require('../worker/load/poisonPill');
const { runChild } = require('../worker/runChild');
const { parseEngineCsv } = require('../shared/jobMetrics');

const ROOT = path.resolve(__dirname, '..');
const TMP = fs.mkdtempSync(path.join(os.tmpdir(), 'hft-'));
const CXX = ['-O2', '-std=c++17', `-I${ROOT}/core/include`];
const gxx = (...args) => execFileSync('g++', [...CXX, ...args], { stdio: 'pipe' });
const core = (glob) => fs.readdirSync(path.join(ROOT, glob)).filter((f) => f.endsWith('.cpp')).map((f) => path.join(ROOT, glob, f));

const WRAPPER = path.join(TMP, 'wrapper');
const VERIFIER = path.join(TMP, 'verifier');
test.before(() => {
    gxx(...core('core/src'), '-o', WRAPPER, '-lpthread');
    gxx(`${ROOT}/native/verifier.cpp`, `${ROOT}/core/src/Hash.cpp`, '-o', VERIFIER);
});
test.after(() => fs.rmSync(TMP, { recursive: true, force: true }));

function buildEngine(source) {
    const out = path.join(TMP, path.basename(source, '.cpp'));
    if (!fs.existsSync(out)) gxx(`${ROOT}/core/engine/Shim.cpp`, path.join(ROOT, source), '-o', out, '-lpthread');
    return out;
}

const TYPE = { limit: 1, market: 2, cancel: 3 };
function order({ seq, price, qty = 0, client = 1, inst = 1, side = 1, type = 'limit' }) {
    const b = Buffer.alloc(32);
    b.writeBigUInt64LE(BigInt(seq), 0);
    b.writeBigUInt64LE(BigInt(price), 8);
    b.writeUInt32LE(qty, 16);
    b.writeUInt32LE(client, 20);
    b.writeUInt16LE(inst, 24);
    b.writeUInt8(side, 26);
    b.writeUInt8(TYPE[type], 27);
    return b;
}

// Random but reproducible flow with crossings, cancels, duplicates and self-trades.
// Some orders arrive ahead of a lower sequence id, as they do from parallel bots.
function randomFlow(n, startSeq = 1) {
    let state = 12345;
    const rand = (k) => { state = (state * 1103515245 + 12345) % 2147483648; return Math.floor(state / 65536) % k; };
    const out = [];
    const instruments = [];
    for (let i = 0; i < n; i++) {
        const seq = startSeq + i;
        const common = { inst: 1 + rand(4), side: 1 + rand(2), client: 1 + rand(20) };
        const roll = rand(100);
        const target = i > 0 ? rand(i) : 0;
        if (roll < 25 && i > 0) common.inst = instruments[target];
        instruments.push(common.inst);
        if (roll < 25 && i > 0) out.push(order({ ...common, seq, type: 'cancel', price: startSeq + target }));
        else if (roll < 35) out.push(order({ ...common, seq, type: 'market', price: 0, qty: 1 + rand(200) }));
        else out.push(order({ ...common, seq, price: 1000 + rand(40), qty: 1 + rand(50) }));
        if (roll === 99) out.push(out.at(-1));
    }
    for (let i = 0; i + 1 < out.length; i += 5) [out[i], out[i + 1]] = [out[i + 1], out[i]];
    return out;
}

let nextPort = 18080;
async function startRun(t, engineSource, mode) {
    const id = nextPort++;
    const dir = fs.mkdtempSync(path.join(TMP, 'run-'));
    const engineDir = fs.mkdtempSync(path.join(TMP, 'eng-'));
    const env = { ...process.env, HFT_CHANNEL: `/hft_t${process.pid}_${id}`, HFT_PORT: String(id), HFT_RUN_MODE: mode };
    const engineBinary = buildEngine(engineSource);
    const wrapper = spawn(WRAPPER, [], { cwd: dir, env });
    const run = { dir, port: id, log: '', exited: false };
    wrapper.stdout.on('data', (d) => { run.log += d; });
    const exit = new Promise((r) => wrapper.on('close', () => { run.exited = true; r(); }));
    run.waitFor = async (text, ms = 15000) => {
        const deadline = Date.now() + ms;
        while (!run.log.includes(text)) {
            assert.ok(Date.now() < deadline && !run.exited, `no "${text}" in:\n${run.log}`);
            await new Promise((r) => setTimeout(r, 10));
        }
    };
    await run.waitFor('Channel ready');
    const engine = spawn(engineBinary, [], { cwd: engineDir, env, stdio: 'ignore' });
    run.exit = exit;
    t.after(() => { engine.kill('SIGKILL'); wrapper.kill('SIGKILL'); });
    return run;
}

const send = (port, buffers) => new Promise((resolve) => {
    const s = net.connect(port, '127.0.0.1', () => s.end(Buffer.concat(buffers)));
    s.on('error', () => { });
    s.on('close', resolve);
    s.resume();
});

async function correctness(t, engine, flow = randomFlow(20000)) {
    const run = await startRun(t, engine, 'correctness');
    await run.waitFor('Probe 1 listening');
    await send(run.port, flow);
    await send(run.port, [buildPoisonPillBuffer(1)]);
    await run.exit;
    run.metrics = parseEngineCsv(fs.readFileSync(path.join(run.dir, 'probe_1_metrics.txt'), 'utf8'));
    run.sent = flow.length;
    return run;
}

for (const level of ['L1', 'L2', 'L3', 'L4', 'L5']) {
    test(`${level} matches the golden model`, async (t) => {
        const run = await correctness(t, `examples/${level}.cpp`);
        assert.equal(run.metrics.shutdown_reason, 'graceful');
        assert.equal(run.metrics.orders_processed, run.sent);
        assert.ok(run.metrics.trades_executed > 1000);
        await runChild(VERIFIER, [run.dir, run.sent]);
    });
}

test('an engine that does nothing is rejected', async (t) => {
    const run = await correctness(t, 'tests/engines/noop.cpp');
    await assert.rejects(runChild(VERIFIER, [run.dir, run.sent]), /Trade count mismatch/);
});

test('a crash is reported as a breach, not a hang', async (t) => {
    const run = await correctness(t, 'tests/engines/crash.cpp');
    assert.equal(run.metrics.shutdown_reason, 'sla_breach');
    assert.equal(run.metrics.orders_processed, 99);
});

test('corrupting the shared memory is caught', async (t) => {
    const run = await correctness(t, 'tests/engines/scribbler.cpp');
    assert.equal(run.metrics.shutdown_reason, 'protocol_violation');
});

test('forged result files never reach the results directory', async (t) => {
    const run = await startRun(t, 'tests/engines/forger.cpp', 'correctness');
    await new Promise((r) => setTimeout(r, 1500));
    assert.ok(!run.log.includes('listening'));
    assert.deepEqual(fs.readdirSync(run.dir), []);
});

test('the verifier rejects empty and incomplete order logs', async (t) => {
    const run = await correctness(t, 'examples/L4.cpp');
    await assert.rejects(runChild(VERIFIER, [run.dir, run.sent + 1]), /load generator sent/);
    fs.writeFileSync(path.join(run.dir, 'input_ledger.bin'), '');
    await assert.rejects(runChild(VERIFIER, [run.dir]), /order log is empty/);
});

test('a late poison pill cannot end or overwrite another probe', async (t) => {
    const run = await startRun(t, 'examples/L4.cpp', 'capacity');
    const metrics = (n) => parseEngineCsv(fs.readFileSync(path.join(run.dir, `probe_${n}_metrics.txt`), 'utf8'));

    await run.waitFor('Probe 1 listening');
    await send(run.port, randomFlow(5000));
    await send(run.port, [buildPoisonPillBuffer(1)]);
    await run.waitFor('Probe 2 listening');

    await send(run.port, [buildPoisonPillBuffer(1)]);
    await run.waitFor('Ignored stale poison pill');
    await send(run.port, randomFlow(3000));
    await send(run.port, [buildPoisonPillBuffer(2)]);
    await run.waitFor('Probe 3 listening');

    assert.equal(metrics(1).orders_processed, randomFlow(5000).length);
    assert.equal(metrics(2).orders_processed, randomFlow(3000).length);
    assert.ok(metrics(2).p99 >= metrics(2).p50);
    await runChild(VERIFIER, [run.dir, randomFlow(3000).length]);
});

test('capacity mode starts only once the whole load is queued', async (t) => {
    const run = await startRun(t, 'examples/L4.cpp', 'capacity');
    const flow = randomFlow(5000);
    await run.waitFor('Probe 1 listening');
    await send(run.port, flow);
    await new Promise((r) => setTimeout(r, 500));
    await send(run.port, [buildPoisonPillBuffer(1)]);
    await run.waitFor('Probe 2 listening');

    const metrics = parseEngineCsv(fs.readFileSync(path.join(run.dir, 'probe_1_metrics.txt'), 'utf8'));
    assert.equal(metrics.orders_processed, flow.length);
    assert.ok(metrics.processing_duration_ns < 400e6, 'time spent waiting for load was counted');
    await runChild(VERIFIER, [run.dir, flow.length]);
});
