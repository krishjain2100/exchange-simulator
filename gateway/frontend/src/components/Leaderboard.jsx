import { formatNumber, shortJobId } from '../format';
import { usePolling } from '../usePolling';
import { RunMetrics } from './Metrics';
import { StopReasons } from './StopReasons';

function LeaderboardCard({ entry, rank }) {
  return (
    <article className="leaderboardCard">
      <div className="cardHeader">
        <div className="cardIdentity">
          <span className="cardRank">#{rank}</span>
          <span className="cardTeam">{entry.team}</span>
          <code className="jobId">{shortJobId(entry.best_job_id)}</code>
        </div>
        <span className="cardScore">{formatNumber(entry.score_metrics.final_score)}</span>
      </div>
      <RunMetrics run={entry} />
      <StopReasons run={entry} />
    </article>
  );
}

export function Leaderboard() {
  const entries = usePolling('/api/leaderboard');
  return (
    <div className="panel leaderboardPanel">
      <div className="panelHeader"><h2>Leaderboard</h2></div>
      <div className="panelBody scrollPanel">
        {entries.length === 0 ? (
          <div className="emptyState">No passing engines yet.</div>
        ) : (
          <div className="leaderboardList">
            {entries.map((entry, index) => (
              <LeaderboardCard key={entry.team} entry={entry} rank={index + 1} />
            ))}
          </div>
        )}
      </div>
    </div>
  );
}
