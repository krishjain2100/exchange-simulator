#pragma once
// Shared-memory channel between the trusted wrapper and the contestant engine.
//
// The two sides run in separate processes (and separate containers). Requests are
// numbered from 1, and each gets zero or more messages followed by an answer. Up
// to kMaxOutstanding requests may be waiting at once.
//
// Both sides touch this memory for every order, and a cache line that one core
// takes from another costs tens of nanoseconds. The layout exists to move few lines,
// and never to have both sides busy on the same one.
//
// The contestant can write anything, anywhere in this mapping. The wrapper must
// therefore keep its own state in private memory and validate all it reads.
#include "Order.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace Channel {

constexpr const char *kDefaultName = "/hft_channel";
// Enough that two engine threads both have work to do, and that an engine can
// usefully look ahead. A power of two.
constexpr size_t kMaxOutstanding = 64;
// With twice as many slots as waiting requests, the wrapper always writes far from
// where the engine is reading.
constexpr size_t kRequestSlots = 2 * kMaxOutstanding;
constexpr uint32_t kMaxThreads = 2;
// Messages that fit in the channel at once, per engine thread. A power of two.
constexpr size_t kSlots = 1 << 14;
constexpr size_t kSlotMask = kSlots - 1;
// 128 bytes on Apple chips. On x86 it is 64, but lines are often fetched in pairs.
constexpr size_t kCacheLine = 128;

// Besides orders, the wrapper sends commands. They travel as an order whose type is
// no real order type, and only while nothing else is waiting.
enum class Command : uint64_t { Clear = 1, GetRestingOrders = 2, Exit = 3 };
constexpr OrderType kCommandType{0};

inline Order MakeCommand(Command command, uint16_t instrument = 0) {
  Order order{};
  order.type = kCommandType;
  order.sequence_id = static_cast<uint64_t>(command);
  order.instrument_id = instrument;
  return order;
}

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
static_assert(sizeof(Message) == 32, "Two messages per 64 bytes");

// One slot of the request queue. The wrapper writes it, and every engine thread
// reads it to see whether the order is its own.
//
// A slot is reused for the request kRequestSlots later. With two engine threads, one
// that has had no orders of its own for a while may still be reading it by then, and
// must not mistake a half-overwritten slot for its old contents. So the writer takes
// the id away first and puts the new one in last, and the reader checks the id
// before and after copying. This is a "seqlock".
//
// The id takes the place of the order's padding, so that two requests fit in 64
// bytes. 32 bits are enough to number 4 billion requests; a sandbox sees under 50
// million.
struct alignas(32) Request {
  static constexpr uint32_t kNone = 0; // Requests are numbered from 1.
  static constexpr size_t kOrderBytes = offsetof(Order, _pad);

  unsigned char order_bytes[kOrderBytes];
  std::atomic<uint32_t> id;

  // `has_two_readers` is whether the engine has a second thread. A lone reader
  // has answered a request before its slot is reused, so it can't be caught out
  // and is spared the fence. That costs about 4 ns an order on an Apple M4.
  void Write(uint64_t new_id, const Order &order, bool has_two_readers) {
    if (has_two_readers) {
      id.store(kNone, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
    }
    std::memcpy(order_bytes, &order, kOrderBytes);
    id.store(static_cast<uint32_t>(new_id), std::memory_order_release);
  }

  // Copies request `wanted`. False if the slot holds another one, or is being
  // reused.
  bool Read(uint64_t wanted, Order &order) const {
    if (id.load(std::memory_order_acquire) != wanted)
      return false;
    // The whole slot, id included: copying 28 bytes takes two overlapping moves, and
    // an engine that then reads a field across the overlap stalls for over 10 ns.
    std::memcpy(&order, static_cast<const void *>(this), sizeof(Order));
    std::atomic_thread_fence(std::memory_order_acquire);
    return id.load(std::memory_order_relaxed) == wanted;
  }
};
static_assert(sizeof(Request) == sizeof(Order), "The id takes the place of the padding");

// Each request has its own answer, so engine threads can finish in any order.
// The id is written last (release).
struct Answer {
  std::atomic<uint64_t> id;
  std::atomic<uint32_t> thread; // whose messages these are
  std::atomic<uint32_t> message_count;
};
static_assert(sizeof(Answer) == 16, "Four answers per 64 bytes");

// One engine thread's messages.
struct Lane {
  alignas(kCacheLine) std::atomic<uint64_t> head; // wrapper writes: messages consumed
  // Engine writes, only when one request fills every slot: messages published so
  // far, and the request they belong to.
  alignas(kCacheLine) std::atomic<uint64_t> tail;
  std::atomic<uint64_t> full_request;
  alignas(kCacheLine) Message slots[kSlots];
};

struct Layout {
  alignas(kCacheLine) Request requests[kRequestSlots]; // wrapper writes
  alignas(kCacheLine) Answer answers[kRequestSlots];   // engine writes
  Lane lanes[kMaxThreads];
  std::atomic<uint32_t> engine_threads; // engine writes, before its first answer

  Request &RequestSlot(uint64_t id) { return requests[id & (kRequestSlots - 1)]; }
  Answer &AnswerSlot(uint64_t id) { return answers[id & (kRequestSlots - 1)]; }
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
