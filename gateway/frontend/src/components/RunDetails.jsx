import {
  formatDuration, formatLatency, formatLevel, formatNumber, formatPercent, formatRate,
} from '../format';

// What ended the steady-load climb. Reaching the top level needs no explanation.
const LIMITS = {
  queue_overflow: 'Queue overflowed',
  sla_breach: 'Fell behind',
  protocol_violation: 'Malformed results',
  replay_error: 'Load generator error',
  load_shortfall: 'Load generator limit',
  orders_lost: 'Orders lost',
  zero_trades: 'No trades',
  health_breach_queue_depth: 'Queue too deep',
  health_breach_latency: 'Too slow per order',
  health_breach_queue_depth_and_latency: 'Queue too deep and too slow per order',
};

function Group({ title, note, rows }) {
  return (
    <div className="detailGroup">
      <h3>{title}</h3>
      <p>{note}</p>
      <dl>
        {rows.filter(([, value]) => value).map(([label, value]) => (
          <div key={label}><dt>{label}</dt><dd>{value}</dd></div>
        ))}
      </dl>
    </div>
  );
}

// `run` is a job or a leaderboard entry. Phases that have not finished are left out.
export function RunDetails({ run, jobId }) {
  const { phase1_metrics: correctness, capacity_metrics: capacity, phase2_metrics: steady } = run;
  return (
    <div className="runDetails">
      {run.error && <pre className="runError">{run.error}</pre>}
      <div className="detailGroups">
        {correctness && (
          <Group
            title="Correctness"
            note="Every trade checked against a reference engine."
            rows={[
              ['Orders', formatNumber(correctness.orders_processed)],
              ['Trades', formatNumber(correctness.trades_executed)],
              ['Run time', formatDuration(correctness.processing_duration_ns / 1_000_000)],
            ]}
          />
        )}
        {capacity && (
          <Group
            title="Capacity"
            note="Flat out, best of five runs. This sets the score."
            rows={[
              ['Orders', formatRate(capacity.capacity_ops)],
              ['p50 latency', formatLatency(capacity.p50)],
              ['p90 latency', formatLatency(capacity.p90)],
              ['p99 latency', formatLatency(capacity.p99)],
              ['Run spread', formatPercent(capacity.spread_percent)],
            ]}
          />
        )}
        {steady && (
          <Group
            title="Steady load"
            note="Highest live rate it kept up with. Not scored."
            rows={[
              ['Level', formatLevel(steady.peak_multiplier)],
              ['Orders', formatRate(steady.max_ops)],
              ['p50 response', formatLatency(steady.ack_p50)],
              ['p90 response', formatLatency(steady.ack_p90)],
              ['p99 response', formatLatency(steady.ack_p99)],
              ['Stopped by', LIMITS[steady.shutdown_reason]],
            ]}
          />
        )}
      </div>
      {!correctness && !run.error && <p className="detailNote">Results appear here as each stage finishes.</p>}
      {jobId && <p className="detailNote">From {jobId}</p>}
    </div>
  );
}
