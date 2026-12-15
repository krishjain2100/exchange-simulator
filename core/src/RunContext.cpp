#include "RunContext.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {

RunMode ModeFromEnv() {
  const char *mode = std::getenv("HFT_RUN_MODE");
  if (mode != nullptr && std::strcmp(mode, RUN_MODE_CAPACITY) == 0)
    return RunMode::Capacity;
  return RunMode::Correctness;
}

// Fault the pages in now so the first probe doesn't pay for it.
template <typename T> void Prefault(std::vector<T> &v, size_t n) {
  v.resize(n);
  v.clear();
}

} // namespace

RunContext::RunContext()
    : mode_(ModeFromEnv()),
      order_queue_(std::make_unique<MpscRingBuffer<Order, ORDER_QUEUE_CAPACITY>>()) {
  Prefault(input_ledger, RESERVED_ORDERS);
  if (mode_ == RunMode::Capacity)
    Prefault(latencies, RESERVED_ORDERS);
}

void RunContext::EnqueueOrder(const Order &order) {
  while (!order_queue_->try_enqueue(order)) {
    if (shutdown_.load())
      return;
    std::this_thread::yield();
  }
  if (dispatcher_waiting_.load(std::memory_order_acquire))
    queue_cv_.notify_one();
}

bool RunContext::DequeueOrder(Order &out, size_t &queue_depth) {
  for (;;) {
    if (shutdown_.load(std::memory_order_relaxed))
      return false;

    // Read before the dequeue attempt: orders enqueued before ingress closed
    // are then guaranteed to be visible to it.
    const bool closed = ingress_closed_.load(std::memory_order_acquire);
    if (order_queue_->try_dequeue(out)) {
      queue_depth = order_queue_->size() + 1;
      return true;
    }
    if (closed)
      return false;

    // The producer does not take the lock, so a wake-up can be missed. The
    // timeout bounds how long that costs.
    std::unique_lock<std::mutex> lock(queue_mutex_);
    dispatcher_waiting_.store(true);
    queue_cv_.wait_for(lock, std::chrono::milliseconds(1), [this] {
      return !order_queue_->empty() || ingress_closed_.load() || shutdown_.load();
    });
    dispatcher_waiting_.store(false);
  }
}

void RunContext::WaitForIngressComplete() {
  std::unique_lock<std::mutex> lock(queue_mutex_);
  queue_cv_.wait(lock, [this] { return ingress_closed_.load(); });
}

void RunContext::SignalIngressComplete() {
  std::lock_guard<std::mutex> lock(queue_mutex_);
  ingress_closed_.store(true);
  queue_cv_.notify_all();
}

void RunContext::SignalShutdown() {
  std::lock_guard<std::mutex> lock(queue_mutex_);
  shutdown_.store(true);
  ingress_closed_.store(true);
  queue_cv_.notify_all();
}

void RunContext::ResetForNextProbe() {
  // Both threads have been joined. Drain in place instead of rebuilding 400 MB.
  Order discard;
  while (order_queue_->try_dequeue(discard)) {
  }
  ingress_closed_.store(false);
  shutdown_.store(false);
  dispatcher_waiting_.store(false);
  latencies.clear();
  input_ledger.clear();
  ++probe_id_;
}
