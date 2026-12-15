export const STAGES = ['Compile', 'Correctness', 'Capacity'];

// The worker status for each stage.
const STATUSES = ['compiling', 'phase1_running', 'phase2_running'];

// Index into STAGES, or -1 if the job is not in one.
const stageIndex = (status) => STATUSES.indexOf(status);

export function isFinished(job) {
  return job.status === 'passed' || job.status === 'failed';
}

export function isRunning(job) {
  return stageIndex(job.status) >= 0;
}

// One of 'done', 'active', 'failed' or 'pending' for each stage.
export function stageStates(job) {
  if (job.status === 'passed') return STAGES.map(() => 'done');
  const failed = job.status === 'failed';
  const current = stageIndex(failed ? job.failed_during : job.status);
  return STAGES.map((_, index) => {
    if (index < current) return 'done';
    if (index === current) return failed ? 'failed' : 'active';
    return 'pending';
  });
}

export function describeProgress(job) {
  return ['Compiling', 'Checking correctness', 'Measuring capacity'][stageIndex(job.status)];
}
