import { formatLatency, formatNumber, formatPercent, formatRate } from '../format';

function Group({ title, note, rows }) {
  return (
    <div className="detailGroup">
      <div>
        <h3>{title}</h3>
        <p>{note}</p>
      </div>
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
            note="Every trade must match a reference engine."
            rows={[
              ['Orders', formatNumber(correctness.orders_processed)],
              ['Trades', formatNumber(correctness.trades_executed)],
            ]}
          />
        )}
        {capacity && (
          <Group
            title="Capacity"
            note="Flat out. The best run sets the score."
            rows={[
              ['Orders', formatRate(capacity.capacity_ops)],
              ['p50', formatLatency(capacity.p50)],
              ['p90', formatLatency(capacity.p90)],
              ['p99', formatLatency(capacity.p99)],
              ['Runs', formatNumber(capacity.runs)],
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
