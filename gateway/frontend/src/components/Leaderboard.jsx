import { Fragment, useState } from 'react';
import { formatLatency, formatLevel, formatNumber, formatPercent, formatRate } from '../format';
import { RunDetails } from './RunDetails';

const COLUMN_COUNT = 7;

function Entry({ entry, rank, topScore }) {
  const [open, setOpen] = useState(false);
  const { final_score: score } = entry.score_metrics;
  return (
    <Fragment>
      {/* The button gives keyboard access; its clicks bubble up to the row. */}
      <tr className="entry" onClick={() => setOpen(!open)}>
        <td className="rank">{rank}</td>
        <th scope="row">
          <button type="button" className="rowToggle" aria-expanded={open}>{entry.team}</button>
        </th>
        <td className="score">
          <span className="scoreValue">{formatNumber(score)}</span>
          <span className="scoreBar"><span style={{ width: `${(score / topScore) * 100}%` }} /></span>
        </td>
        <td>{formatRate(entry.capacity_metrics.capacity_ops)}</td>
        <td>{formatLatency(entry.capacity_metrics.p99)}</td>
        <td className="optional">{formatPercent(entry.capacity_metrics.spread_percent)}</td>
        <td className="optional">{formatLevel(entry.phase2_metrics.peak_multiplier)}</td>
      </tr>
      {open && (
        <tr className="entryDetails">
          <td colSpan={COLUMN_COUNT}><RunDetails run={entry} jobId={entry.best_job_id} /></td>
        </tr>
      )}
    </Fragment>
  );
}

export function Leaderboard({ entries }) {
  return (
    <section>
      <div className="sectionHeader">
        <h2>Leaderboard</h2>
        <p>Each team’s best run. Score is orders per second, reduced as p99 latency grows.</p>
      </div>
      {entries?.length > 0 ? (
        <div className="tableWrap">
          <table className="leaderboard">
            <thead>
              <tr>
                <th scope="col" className="rank">#</th>
                <th scope="col">Team</th>
                <th scope="col" className="score">Score</th>
                <th scope="col">Orders</th>
                <th scope="col">p99</th>
                <th scope="col" className="optional">Run spread</th>
                <th scope="col" className="optional">Steady load</th>
              </tr>
            </thead>
            <tbody>
              {entries.map((entry, index) => (
                <Entry
                  key={entry.team}
                  entry={entry}
                  rank={index + 1}
                  topScore={entries[0].score_metrics.final_score}
                />
              ))}
            </tbody>
          </table>
        </div>
      ) : (
        <p className="empty">{entries ? 'No engine has passed yet. The first one takes the top spot.' : 'Loading…'}</p>
      )}
    </section>
  );
}
