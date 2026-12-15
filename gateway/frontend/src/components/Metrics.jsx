import { formatField } from '../format';

const LABELS = {
  orders_processed: 'Orders',
  trades_executed: 'Trades',
  max_ops: 'Max ops',
  processing_duration_ns: 'Processing time',
  capacity_ops: 'Capacity',
  spread_percent: 'Run spread',
  peak_multiplier: 'Sustained level',
  p50: 'Engine p50',
  p90: 'Engine p90',
  p99: 'Engine p99',
  ack_p50: 'Ack p50',
  ack_p90: 'Ack p90',
  ack_p99: 'Ack p99',
  final_score: 'Score',
  p99_penalty: 'p99 penalty',
};

const ENGINE_LATENCY = ['p50', 'p90', 'p99'];
const ACK_LATENCY = ['ack_p50', 'ack_p90', 'ack_p99'];

function MetricRow({ metrics, fields, highlight, className = '' }) {
  return (
    <div className={`metricGrid ${className}`}>
      {fields.map((field) => (
        <div key={field} className="metricCell">
          <span className="metricLabel">{LABELS[field]}</span>
          <span className={`metricValue ${field === highlight ? 'accent' : ''}`}>
            {formatField(field, metrics[field])}
          </span>
        </div>
      ))}
    </div>
  );
}

function MetricBlock({ title, metrics, progress, fields, highlight, latencies = [] }) {
  if (!metrics && !progress) return null;
  return (
    <div className="metricBlock">
      <div className="metricBlockTitle">
        {title}
        {progress && <span className="metricPending">{progress}</span>}
      </div>
      {metrics && <MetricRow metrics={metrics} fields={fields} highlight={highlight} />}
      {metrics && latencies.map((row) => (
        <MetricRow key={row[0]} metrics={metrics} fields={row} className="latencyRow" />
      ))}
    </div>
  );
}

// `run` is a job or a leaderboard entry. `progress` names the phase in flight.
export function RunMetrics({ run, progress = {} }) {
  return (
    <div className="metricStack">
      <MetricBlock
        title="Phase 1 · Correctness"
        metrics={run.phase1_metrics}
        progress={progress.phase1}
        fields={['orders_processed', 'trades_executed', 'processing_duration_ns']}
      />
      <MetricBlock
        title="Phase 2 · Capacity"
        metrics={run.capacity_metrics}
        progress={progress.capacity}
        fields={['capacity_ops', 'spread_percent']}
        highlight="capacity_ops"
        latencies={[ENGINE_LATENCY]}
      />
      <MetricBlock
        title="Phase 2 · Steady load"
        metrics={run.phase2_metrics}
        progress={progress.steady}
        fields={['peak_multiplier', 'max_ops']}
        latencies={[ACK_LATENCY]}
      />
    </div>
  );
}
