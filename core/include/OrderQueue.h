#pragma once
#include "Constants.h"
#include "MpscRingBuffer.h"
#include "Order.h"
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>

// Passes the bots' orders from the network thread to the thread that runs the
// engine.
class OrderQueue {
public:
  OrderQueue();

  void Push(const Order &order);
  // Waits for an order. False once the queue is closed and empty, or stopped.
  bool Pop(Order &out, size_t &queue_depth);

  // No more orders will come. The ones already queued can still be taken.
  void Close();
  // Ends the run at once and abandons whatever is queued.
  void Stop();
  bool IsClosed() const { return closed_.load(); }

private:
  std::unique_ptr<MpscRingBuffer<Order, ORDER_QUEUE_CAPACITY>> orders_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::atomic<bool> closed_{false};
  std::atomic<bool> stopped_{false};
  std::atomic<bool> consumer_waiting_{false};
};
