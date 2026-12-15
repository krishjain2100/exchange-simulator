export function shortJobId(id) {
  if (!id) return '—';
  return id.length <= 16 ? id : `${id.slice(0, 10)}…${id.slice(-6)}`;
}

export function prettyTime(ms) {
  return ms
    ? new Date(ms).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })
    : '—';
}

export function formatDuration(ms) {
  if (ms == null || ms < 0) return '—';
  const totalSec = Math.floor(ms / 1000);
  if (totalSec < 60) return `${totalSec}s`;
  const min = Math.floor(totalSec / 60);
  const sec = totalSec % 60;
  return sec ? `${min}m ${sec}s` : `${min}m`;
}

export function formatNumber(value) {
  return value == null ? '—' : value.toLocaleString();
}

function formatDurationFromNs(ns) {
  if (ns == null || ns < 0) return '—';
  if (ns < 1_000_000) return `${(ns / 1000).toFixed(1)} µs`;
  const ms = ns / 1_000_000;
  if (ms < 1000) return `${ms.toFixed(ms >= 100 ? 0 : 1)} ms`;
  const sec = ms / 1000;
  if (sec < 60) return `${sec.toFixed(sec >= 10 ? 1 : 2)} s`;
  const min = Math.floor(sec / 60);
  const remSec = sec % 60;
  return remSec >= 1 ? `${min}m ${Math.round(remSec)}s` : `${min}m`;
}

const FIELD_FORMATS = {
  p99_penalty: (value) => value.toFixed(3),
  peak_multiplier: (value) => `${value}×`,
  spread_percent: (value) => `${value}%`,
  processing_duration_ns: formatDurationFromNs,
  max_ops: (value) => `${Math.round(value / 1000)}k ops/s`,
  capacity_ops: (value) => `${(value / 1_000_000).toFixed(2)}M ops/s`,
  p50: (value) => `${formatNumber(value)} ns`,
  p90: (value) => `${formatNumber(value)} ns`,
  p99: (value) => `${formatNumber(value)} ns`,
  ack_p50: formatDurationFromNs,
  ack_p90: formatDurationFromNs,
  ack_p99: formatDurationFromNs,
};

export function formatField(key, value) {
  if (value == null) return '—';
  return (FIELD_FORMATS[key] ?? formatNumber)(value);
}
