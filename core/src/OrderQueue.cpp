#include "OrderQueue.h"
#include <chrono>
#include <thread>

OrderQueue::OrderQueue()
    : orders_(std::make_unique<MpscRingBuffer<Order, ORDER_QUEUE_CAPACITY>>()) {}

void OrderQueue::Push(const Order &order) {
  while (!orders_->try_enqueue(order)) {
    if (stopped_.load())
      return;
    std::this_thread::yield();
  }
  if (consumer_waiting_.load(std::memory_order_acquire))
    changed_.notify_one();
}

bool OrderQueue::Pop(Order &out, size_t &queue_depth) {
  for (;;) {
    if (stopped_.load(std::memory_order_relaxed))
      return false;

    // Read before trying to take an order: everything queued before the close
    // is then guaranteed to be visible.
    const bool closed = closed_.load(std::memory_order_acquire);
    if (orders_->try_dequeue(out)) {
      queue_depth = orders_->size() + 1;
      return true;
    }
    if (closed)
      return false;

    // Push does not take the lock, so a wake-up can be missed. The timeout
    // bounds how long that costs.
    std::unique_lock<std::mutex> lock(mutex_);
    consumer_waiting_.store(true);
    changed_.wait_for(lock, std::chrono::milliseconds(1), [this] {
      return !orders_->empty() || closed_.load() || stopped_.load();
    });
    consumer_waiting_.store(false);
  }
}

void OrderQueue::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  closed_.store(true);
  changed_.notify_all();
}

void OrderQueue::Stop() {
  std::lock_guard<std::mutex> lock(mutex_);
  stopped_.store(true);
  closed_.store(true);
  changed_.notify_all();
}
