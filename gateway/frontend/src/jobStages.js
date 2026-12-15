export const STAGES = ['Compile', 'Correctness', 'Capacity', 'Steady load'];

// Maps a worker status, such as "phase2_running (8x - attempt 1)", to an index in STAGES.
function stageIndex(status = '') {
  if (status === 'compiling') return 0;
  if (status === 'phase1_running') return 1;
  if (status === 'phase2_running (capacity)') return 2;
  if (status.startsWith('phase2_running')) return 3;
  return -1;
}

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
  const level = job.status.match(/\((\d+)x - attempt (\d+)\)/);
  if (level) return `Steady load at ${level[1]}×, attempt ${level[2]}`;
  return ['Compiling', 'Checking correctness', 'Measuring capacity', 'Starting steady load'][stageIndex(job.status)];
}
