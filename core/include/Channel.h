#pragma once
// Shared-memory channel between the trusted wrapper and the contestant engine.
//
// The two sides run in separate processes (and separate containers). Requests are
// numbered from 1, and each gets zero or more messages followed by an answer. Up
// to kMaxOutstanding requests may be waiting at once.
//
// The contestant can write anything, anywhere in this mapping. The wrapper must
// therefore keep its own state in private memory and validate all it reads.
#include "Order.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace Channel {

constexpr const char *kDefaultName = "/hft_channel";
// Enough that two engine threads both have work to do, and that an engine can
// usefully look ahead. A power of two.
constexpr size_t kMaxOutstanding = 64;
constexpr uint32_t kMaxThreads = 2;
// Messages that fit in the channel at once, per engine thread. A power of two.
constexpr size_t kSlots = 1 << 14;
constexpr size_t kSlotMask = kSlots - 1;

enum class Command : uint32_t { ProcessOrder = 1, Clear = 2, GetRestingOrders = 3, Exit = 4 };
enum class MessageKind : uint16_t { Trade = 1, Resting = 2 };

// TRADE:   a = maker seq, b = taker seq, c = price, d = quantity
// RESTING: a = seq, b = price, c = client << 32 | side << 8 | type, d = quantity
struct Message {
  uint64_t a;
  uint64_t b;
  uint64_t c;
  uint32_t d;
  uint16_t instrument;
  MessageKind kind;
};
static_assert(sizeof(Message) == 32, "Two messages per cache line");

// One slot of the request queue. The wrapper writes it, and every engine thread
// reads it to see whether the order is its own.
//
// A slot is reused as soon as its request is answered. With two engine threads,
// the one that did not answer may still be reading it at that moment, and must
// not mistake a half-overwritten slot for its old contents. So the writer takes
// the id away first and puts the new one in last, and the reader checks the id
// before and after copying. This is a "seqlock".
struct alignas(64) Request {
  static constexpr uint64_t kNone = 0; // Requests are numbered from 1.

  std::atomic<uint64_t> id;
  Command command;
  uint32_t instrument;
  Order order;

  // `has_two_readers` is whether the engine has a second thread. A lone reader
  // has answered a request before its slot is reused, so it can't be caught out
  // and is spared the fence. That costs about 4 ns an order on an Apple M4.
  void Write(uint64_t new_id, Command new_command, uint32_t new_instrument,
             const Order &new_order, bool has_two_readers) {
    if (has_two_readers) {
      id.store(kNone, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
    }
    command = new_command;
    instrument = new_instrument;
    order = new_order;
    id.store(new_id, std::memory_order_release);
  }

  // Copies request `wanted`. False if the slot holds another one, or is being
  // reused.
  bool Read(uint64_t wanted, Command &command_out, uint32_t &instrument_out,
            Order &order_out) const {
    if (id.load(std::memory_order_acquire) != wanted)
      return false;
    command_out = command;
    instrument_out = instrument;
    order_out = order;
    std::atomic_thread_fence(std::memory_order_acquire);
    return id.load(std::memory_order_relaxed) == wanted;
  }
};
static_assert(sizeof(Request) == 64, "Request must be one cache line");

// Each request has its own answer, so engine threads can finish in any order.
// The id is written last (release).
struct Answer {
  std::atomic<uint64_t> id;
  std::atomic<uint32_t> thread; // whose messages these are
  std::atomic<uint32_t> message_count;
};
static_assert(sizeof(Answer) == 16, "Four answers per cache line");

// One engine thread's messages.
struct Lane {
  alignas(64) std::atomic<uint64_t> head; // wrapper writes: messages consumed
  // Engine writes, only when one request fills every slot: messages published so
  // far, and the request they belong to.
  alignas(64) std::atomic<uint64_t> tail;
  std::atomic<uint64_t> full_request;
  alignas(64) Message slots[kSlots];
};

struct Layout {
  Request requests[kMaxOutstanding];           // wrapper writes
  alignas(64) Answer answers[kMaxOutstanding]; // engine writes
  Lane lanes[kMaxThreads];
  std::atomic<uint32_t> engine_threads; // engine writes, before its first answer

  Request &RequestSlot(uint64_t id) { return requests[id & (kMaxOutstanding - 1)]; }
  Answer &AnswerSlot(uint64_t id) { return answers[id & (kMaxOutstanding - 1)]; }
};

static_assert(std::atomic<uint64_t>::is_always_lock_free,
              "Atomics must be address-free to work across processes");

inline void CpuRelax() {
#if defined(__x86_64__) || defined(__i386__)
  _mm_pause();
#elif defined(__aarch64__)
  __asm__ __volatile__("yield");
#endif
}

} // namespace Channel
