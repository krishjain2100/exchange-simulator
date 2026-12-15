#pragma once
// Shared-memory channel between the trusted wrapper and the contestant engine.
//
// The two sides run in separate processes (and separate containers). The wrapper
// sends one request at a time; the engine answers with zero or more messages
// followed by a DONE that echoes the request id.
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
constexpr size_t kSlots = 1 << 14;
constexpr size_t kSlotMask = kSlots - 1;

enum class Command : uint32_t { ProcessOrder = 1, Clear = 2, GetRestingOrders = 3, Exit = 4 };
enum class MessageKind : uint16_t { Done = 1, Trade = 2, Resting = 3 };

// DONE:    a = request id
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

// The id is written last (release), so the whole request travels in one cache line.
struct alignas(64) Request {
  std::atomic<uint64_t> id;
  Command command;
  uint32_t instrument;
  Order order;
};
static_assert(sizeof(Request) == 64, "Request must be one cache line");

struct Layout {
  Request request;                          // wrapper writes
  alignas(64) std::atomic<uint64_t> head;   // wrapper writes: messages consumed
  alignas(64) std::atomic<uint64_t> tail;   // engine writes: messages published
  alignas(64) Message slots[kSlots];        // engine writes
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
