const REASONS = {
  graceful: 'Completed',
  queue_overflow: 'Queue overflow',
  sla_breach: 'SLA breach',
  protocol_violation: 'Malformed results',
  replay_error: 'Load generator error',
  load_shortfall: 'Load generator limit',
  orders_lost: 'Orders lost',
  zero_trades: 'No trades',
  health_breach_queue_depth: 'Health breach: queue depth',
  health_breach_latency: 'Health breach: latency',
  health_breach_queue_depth_and_latency: 'Health breach: queue depth & latency',
};

function StopReason({ phase, reason }) {
  if (!REASONS[reason]) return null;
  return (
    <span className={`shutdownTag ${reason === 'graceful' ? 'shutdownTag-ok' : 'shutdownTag-warn'}`}>
      {phase}: {REASONS[reason]}
    </span>
  );
}

// Why each phase ended. For the steady load: what stopped the engine going higher.
export function StopReasons({ run }) {
  return (
    <div className="shutdownTags">
      <StopReason phase="Phase 1" reason={run.phase1_metrics?.shutdown_reason} />
      <StopReason phase="Steady load" reason={run.phase2_metrics?.shutdown_reason} />
    </div>
  );
}
