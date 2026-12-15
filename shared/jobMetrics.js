// Written by Artifacts::WriteMetrics in the trusted wrapper.
const FIELDS = [
    'orders_processed', 'trades_executed', 'processing_duration_ns', 'max_ops', 'shutdown_reason',
    'p50', 'p90', 'p99', 'ack_p50', 'ack_p90', 'ack_p99',
];

function parseEngineCsv(raw) {
    const parts = raw.trim().split(',');
    if (parts.length !== FIELDS.length) return null;

    const metrics = {};
    for (const [i, field] of FIELDS.entries()) {
        if (field === 'shutdown_reason') {
            metrics[field] = parts[i].trim();
            continue;
        }
        const value = Number(parts[i]);
        if (!Number.isSafeInteger(value) || value < 0) return null;
        metrics[field] = value;
    }
    return metrics;
}

// Orders per second, reduced as tail latency grows. The logarithm keeps a single
// slow percentile from outweighing a real difference in speed.
function computeScore({ capacity_ops, p99 }) {
    const p99_penalty = 1 + Math.log(1 + p99 / 1000);
    return { final_score: Math.floor(capacity_ops / p99_penalty), capacity_ops, p99_penalty };
}

module.exports = { parseEngineCsv, computeScore };
