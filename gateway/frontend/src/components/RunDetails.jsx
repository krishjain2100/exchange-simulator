import { formatDuration, formatLatency, formatNumber, formatPercent, formatRate } from '../format';

function Group({ title, note, rows }) {
  return (
    <div className="detailGroup">
      <h3>{title}</h3>
      <p>{note}</p>
      <dl>
        {rows.map(([label, value]) => (
          <div key={label}><dt>{label}</dt><dd>{value}</dd></div>
        ))}
      </dl>
    </div>
  );
}

// `run` is a job or a leaderboard entry. Phases that have not finished are left out.
export function RunDetails({ run, jobId }) {
  const { phase1_metrics: correctness, capacity_metrics: capacity } = run;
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
      </div>
      {!correctness && !run.error && <p className="detailNote">Results appear here as each stage finishes.</p>}
      {jobId && <p className="detailNote">From {jobId}</p>}
    </div>
  );
}
