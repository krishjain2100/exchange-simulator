// Contestant-side runtime. Linked with submission.cpp and run in its own
// container. It holds nothing of value: no results, no clock, no order log.
#include "Channel.h"
#include "ExchangeEngine.h"
#include "Telemetry.h"
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sched.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

using Channel::Command;
using Channel::Message;
using Channel::MessageKind;

namespace {

Channel::Layout *g_channel = nullptr;
uint64_t g_tail = 0;        // next slot to write
uint64_t g_cached_head = 0; // last seen consumer position

// Messages become visible in one batch, with the answer or when the ring fills up.
inline void Push(const Message &msg) {
  if (g_tail - g_cached_head >= Channel::kSlots) {
    g_channel->tail.store(g_tail, std::memory_order_release);
    while (g_tail - (g_cached_head = g_channel->head.load(std::memory_order_acquire)) >=
           Channel::kSlots)
      Channel::CpuRelax();
  }
  g_channel->slots[g_tail & Channel::kSlotMask] = msg;
  ++g_tail;
}

inline void Answer(uint64_t id) {
  Channel::Answer &answer = g_channel->AnswerSlot(id);
  answer.messages_end = g_tail;
  answer.id.store(id, std::memory_order_release);
}

Channel::Layout *Attach(const char *name) {
  for (int attempt = 0; attempt < 100; ++attempt) {
    const int fd = shm_open(name, O_RDWR, 0);
    if (fd >= 0) {
      void *mem = mmap(nullptr, sizeof(Channel::Layout), PROT_READ | PROT_WRITE,
                       MAP_SHARED, fd, 0);
      close(fd);
      if (mem != MAP_FAILED)
        return static_cast<Channel::Layout *>(mem);
    }
    usleep(100'000);
  }
  return nullptr;
}

} // namespace

namespace Telemetry {
void ReportTrade(uint16_t instrument_id, uint64_t maker_sequence_id,
                 uint64_t taker_sequence_id, uint32_t executed_quantity,
                 uint64_t execution_price) {
  Push({maker_sequence_id, taker_sequence_id, execution_price, executed_quantity,
        instrument_id, MessageKind::Trade});
}
} // namespace Telemetry

int main() {
  const char *name = std::getenv("HFT_CHANNEL");
  g_channel = Attach(name != nullptr ? name : Channel::kDefaultName);
  if (g_channel == nullptr) {
    std::fprintf(stderr, "[Engine] Could not attach to the order channel\n");
    return 1;
  }

  ExchangeEngine *engine = CreateEngine();
  engine->Init();
  Answer(0);

  const pid_t parent = getppid();
  uint64_t id = 1;
  uint32_t spins = 0;
  for (;;) {
    const Channel::Request &request = g_channel->RequestSlot(id);
    if (request.id.load(std::memory_order_acquire) != id) {
      Channel::CpuRelax();
      if (++spins >= 64 * 1024) {
        spins = 0;
        sched_yield();
        if (getppid() != parent) // Orphaned: the runner is gone.
          return 0;
      }
      continue;
    }
    spins = 0;
    __builtin_prefetch(&g_channel->RequestSlot(id + 1));

    switch (request.command) {
    case Command::ProcessOrder: {
      const Order order = request.order;
      engine->ProcessOrder(order);
      break;
    }
    case Command::Clear:
      engine->Clear();
      break;
    case Command::GetRestingOrders:
      for (const Order &o : engine->GetRestingOrders(
               static_cast<uint16_t>(request.instrument)))
        Push({o.sequence_id, o.price,
              static_cast<uint64_t>(o.client_id) << 32 |
                  static_cast<uint64_t>(o.side) << 8 | static_cast<uint64_t>(o.type),
              o.quantity, o.instrument_id, MessageKind::Resting});
      break;
    case Command::Exit:
      return 0;
    }
    Answer(id);
    ++id;
  }
}
