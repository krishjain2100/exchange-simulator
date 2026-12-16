import { formatLatency, formatNumber, formatPercent, formatRate } from '../format';

const VERDICTS = { passed: 'Passed', failed: 'Failed', checking: 'Checking…' };

function correctnessVerdict(run) {
  // The counts arrive before the verifier has checked them.
  if (run.capacity_metrics || [run.status, run.failed_during].includes('phase2_running')) return 'passed';
  return run.status === 'failed' ? 'failed' : 'checking';
}

function Verdict({ verdict }) {
  return <span className={`verdict ${verdict}`}>{VERDICTS[verdict]}</span>;
}

function Correctness({ metrics, verdict }) {
  return (
    <section className="phase">
      <h3>Correctness <Verdict verdict={verdict} /></h3>
      <dl className="counts">
        <div><dt>Orders processed</dt><dd>{formatNumber(metrics.orders_processed)}</dd></div>
        <div><dt>Trades made</dt><dd>{formatNumber(metrics.trades_executed)}</dd></div>
      </dl>
    </section>
  );
}

function RunSpeeds({ speeds, bestRun, spread }) {
  const fastest = Math.max(...speeds);
  return (
    <div className="chart">
      <h4>Speed of each run</h4>
      <ol className="runBars">
        {speeds.map((speed, index) => {
          const label = `Run ${index + 1}: ${formatRate(speed)}`;
          return (
            <li key={label} className={index === bestRun ? 'best' : ''} data-label={label}>
              <span role="img" aria-label={label} style={{ height: `${(speed / fastest) * 100}%` }} />
            </li>
          );
        })}
      </ol>
      <p>Run {bestRun + 1} set the score. The slowest run was {formatPercent(spread)} slower than the fastest.</p>
    </div>
  );
}

function Latency({ metrics }) {
  return (
    <div className="chart">
      <h4>Latency</h4>
      <dl className="latencyBars">
        {['p50', 'p90', 'p99'].map((name) => (
          <div key={name}>
            <dt>{name}</dt>
            <span style={{ width: `${(metrics[name] / metrics.p99) * 100}%` }} />
            <dd>{formatLatency(metrics[name])}</dd>
          </div>
        ))}
      </dl>
    </div>
  );
}

function Capacity({ metrics }) {
  return (
    <section className="phase">
      <h3>Capacity</h3>
      <div className="charts">
        {metrics.run_speeds && (
          <RunSpeeds
            speeds={metrics.run_speeds}
            bestRun={metrics.best_run}
            spread={metrics.spread_percent}
          />
        )}
        <Latency metrics={metrics} />
      </div>
    </section>
  );
}

function Failure({ run }) {
  return (
    <section className="phase">
      <h3>
        {run.failed_during === 'phase2_running'
          ? <>Capacity <Verdict verdict="failed" /></>
          : 'What went wrong'}
      </h3>
      <pre className="runError">{run.error}</pre>
    </section>
  );
}

// `run` is a job or a leaderboard entry. Phases that have not finished are left out.
export function RunDetails({ run }) {
  const { phase1_metrics: correctness, capacity_metrics: capacity } = run;
  return (
    <div className="runDetails">
      {correctness ? (
        <div className="phases">
          <Correctness metrics={correctness} verdict={correctnessVerdict(run)} />
          {capacity && <Capacity metrics={capacity} />}
          {run.error && <Failure run={run} />}
        </div>
      ) : (
        run.error
          ? <Failure run={run} />
          : <p className="detailNote">Results appear here as each stage finishes.</p>
      )}
    </div>
  );
}
