#pragma once
#include "Constants.h"
#include "MpscRingBuffer.h"
#include "Order.h"
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

enum class RunMode {
  Correctness, // one run, then exit
  Capacity,    // queue the whole load first, then run the engine flat out
  Benchmark,   // paced load, stopped by the health checks
};

struct QueuedOrder {
  Order order;
  uint64_t ingress_ns; // when the order was read from the socket
};

// Shared runtime state between the network ingress and order-dispatch threads.
class RunContext {
public:
  RunContext();

  // False once the run is over and nothing is left to process.
  bool DequeueOrder(QueuedOrder &out, size_t &queue_depth);
  void EnqueueOrder(const Order &order, uint64_t ingress_ns);

  // All load has arrived; the dispatcher drains the queue first.
  void SignalIngressComplete();
  // Circuit breaker: stop at once and abandon the backlog.
  void SignalShutdown();
  bool IngressClosed() const { return ingress_closed_.load(); }

  // Blocks until the whole load is queued, or the run is shut down.
  void WaitForIngressComplete();

  RunMode Mode() const { return mode_; }
  size_t BreachQueueDepth() const { return breach_queue_depth_; }
  uint64_t BreachProcessNs() const { return breach_process_ns_; }
  uint32_t BreachDebounce() const { return breach_debounce_; }

  // Probes are numbered from 1. A poison pill carries the probe it is meant to
  // end, so one that arrives late cannot end the next probe.
  uint64_t ProbeId() const { return probe_id_; }
  void ResetForNextProbe();

  std::vector<Order> input_ledger;
  std::vector<uint64_t> latencies;     // ProcessOrder round trip
  std::vector<uint64_t> ack_latencies; // socket read -> engine done

private:
  RunMode mode_;
  size_t breach_queue_depth_;
  uint64_t breach_process_ns_;
  uint32_t breach_debounce_;
  uint64_t probe_id_{1};
  std::unique_ptr<MpscRingBuffer<QueuedOrder, ORDER_QUEUE_CAPACITY>> order_queue_;
  std::mutex queue_mutex_;
  std::condition_variable queue_cv_;
  std::atomic<bool> ingress_closed_{false};
  std::atomic<bool> shutdown_{false};
  std::atomic<bool> dispatcher_waiting_{false};
};
