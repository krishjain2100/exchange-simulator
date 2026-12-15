const MISSING = '–';

// Wraps a formatter so that a missing value shows as a dash.
const orDash = (format) => (value) => (value == null ? MISSING : format(value));

export const formatNumber = orDash((value) => value.toLocaleString());
export const formatPercent = orDash((value) => `${value}%`);
export const formatLevel = orDash((value) => `${value}×`);

export const formatRate = orDash((ops) => (
  ops >= 1_000_000 ? `${(ops / 1_000_000).toFixed(2)}M/s` : `${Math.round(ops / 1000)}k/s`
));

export const formatLatency = orDash((ns) => {
  if (ns < 1000) return `${ns} ns`;
  if (ns < 1_000_000) return `${(ns / 1000).toFixed(1)} µs`;
  return `${(ns / 1_000_000).toFixed(1)} ms`;
});

export const formatDuration = orDash((ms) => {
  const seconds = Math.max(0, Math.floor(ms / 1000));
  return seconds < 60 ? `${seconds}s` : `${Math.floor(seconds / 60)}m ${seconds % 60}s`;
});

export const formatTime = orDash((ms) => (
  new Date(ms).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })
));
