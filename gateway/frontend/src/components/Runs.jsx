import { useState } from 'react';
import { formatDuration, formatNumber, formatTime } from '../format';
import { describeProgress, isFinished, isRunning, STAGES, stageStates } from '../jobStages';
import { useNow } from '../useNow';
import { RunDetails } from './RunDetails';

function Stages({ job }) {
  return (
    <ol className="stages">
      {stageStates(job).map((state, index) => (
        <li key={STAGES[index]} className={state}>
          {STAGES[index]}<span className="visuallyHidden">: {state}</span>
        </li>
      ))}
    </ol>
  );
}

function outcomeOf(job, jobsAhead) {
  if (job.status === 'passed') return formatNumber(job.score_metrics.final_score);
  if (job.status === 'failed') return job.error?.split('\n')[0] ?? 'Failed';
  if (isRunning(job)) return describeProgress(job);
  return jobsAhead === 0 ? 'Next in line' : `Waiting for ${jobsAhead} other${jobsAhead === 1 ? '' : 's'}`;
}

function timingOf(job, now) {
  if (isFinished(job)) return `Took ${formatDuration(job.finished_at - (job.started_at ?? job.created_at))}`;
  if (isRunning(job)) return formatDuration(now - job.started_at);
  return `Queued ${formatTime(job.created_at)}`;
}

function Run({ job, jobsAhead, now }) {
  const [open, setOpen] = useState(false);
  const state = isRunning(job) ? 'running' : job.status;
  return (
    <li className={`run ${state}`}>
      <button type="button" className="runSummary" aria-expanded={open} onClick={() => setOpen(!open)}>
        <span className="runTeam">{job.team}<span className="runId">{job.job_id}</span></span>
        <Stages job={job} />
        <span className="runOutcome">{outcomeOf(job, jobsAhead)}</span>
        <span className="runTiming">{timingOf(job, now)}</span>
      </button>
      {open && <RunDetails run={job} />}
    </li>
  );
}

export function Runs({ jobs }) {
  const now = useNow();
  const unfinished = jobs?.filter((job) => !isFinished(job)) ?? [];
  return (
    <section>
      <div className="sectionHeader">
        <h2>Runs</h2>
        <p>One engine runs at a time on each machine, so runs don’t slow each other down.</p>
      </div>
      {jobs?.length > 0 ? (
        <ul className="runs">
          {jobs.map((job) => (
            <Run
              key={job.job_id}
              job={job}
              now={now}
              // Newest first, so everything after this job in the list was submitted earlier.
              jobsAhead={unfinished.length - 1 - unfinished.indexOf(job)}
            />
          ))}
        </ul>
      ) : (
        <p className="empty">{jobs ? 'No runs yet. Submit an engine to start one.' : 'Loading…'}</p>
      )}
    </section>
  );
}
