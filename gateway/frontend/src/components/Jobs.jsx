import { formatDuration, formatNumber, prettyTime, shortJobId } from '../format';
import { useNow } from '../useNow';
import { usePolling } from '../usePolling';
import { RunMetrics } from './Metrics';
import { StopReasons } from './StopReasons';

// The worker reports progress as "phase2_running (8x - attempt 1)".
function parseStatus(status) {
  const [, phase, detail] = status.match(/^(\S+)(?: \((.*)\))?$/) ?? [null, status, undefined];
  return { phase, detail };
}

function progressOf({ phase, detail }) {
  if (phase === 'compiling' || phase === 'phase1_running') return { phase1: 'running' };
  if (phase !== 'phase2_running') return {};
  return detail === 'capacity' ? { capacity: 'running' } : { steady: detail ?? 'running' };
}

function JobCard({ job, now }) {
  const status = parseStatus(job.status);
  const duration = (job.finished_at ?? now) - job.created_at;
  return (
    <article className={`jobCard status-${status.phase}`}>
      <div className="cardHeader">
        <div className="cardIdentity">
          <span className="cardTeam">{job.team}</span>
          <code className="jobId">{shortJobId(job.job_id)}</code>
        </div>
        <div className="cardMeta">
          {job.score_metrics && (
            <span className="cardScore">{formatNumber(job.score_metrics.final_score)}</span>
          )}
          <span className={`statusBadge statusBadge-${status.phase}`}>
            {status.phase.replace(/_/g, ' ')}
          </span>
          <span className="jobTime">{prettyTime(job.created_at)}</span>
        </div>
      </div>
      <RunMetrics run={job} progress={progressOf(status)} />
      <div className="jobCardFooter">
        <StopReasons run={job} />
        <span className="jobDuration">
          {job.finished_at ? 'Total' : 'Elapsed'} {formatDuration(duration)}
        </span>
      </div>
      {job.error && <div className="jobError">{job.error}</div>}
    </article>
  );
}

export function Jobs() {
  const jobs = usePolling('/api/jobs');
  const now = useNow();
  return (
    <div className="panel jobsPanel">
      <div className="panelHeader">
        <h2>Recent Runs</h2>
        <span className="panelHint">{jobs.length} job{jobs.length === 1 ? '' : 's'}</span>
      </div>
      <div className="jobsList scrollPanel">
        {jobs.length === 0
          ? <div className="emptyState">No jobs yet.</div>
          : jobs.map((job) => <JobCard key={job.job_id} job={job} now={now} />)}
      </div>
    </div>
  );
}
