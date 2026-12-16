// Contestant-side runtime. Linked with submission.cpp and run in its own
// container. It holds nothing of value: no results, no clock, no order log.
#include "Channel.h"
#include "ExchangeEngine.h"
#include "LookAhead.h"
#include "Telemetry.h"
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <functional>
#include <sched.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

using Channel::Command;
using Channel::Message;
using Channel::MessageKind;

namespace {

constexpr uint32_t kSpinsBeforeYield = 64 * 1024;

Channel::Layout *g_channel = nullptr;

// Reports the results of one engine thread.
class Outbox {
public:
  void Open(uint32_t thread) {
    thread_ = thread;
    lane_ = &g_channel->lanes[thread];
  }

  void StartRequest(uint64_t id) { request_ = id; }
  uint64_t CurrentRequest() const { return request_; }

  void Push(const Message &message) {
    if (tail_ - known_head_ >= Channel::kSlots)
      WaitForSpace();
    lane_->slots[tail_ & Channel::kSlotMask] = message;
    ++tail_;
  }

  // The request's messages are the ones pushed since the last answer.
  void FinishRequest() {
    Channel::Answer &answer = g_channel->AnswerSlot(request_);
    answer.thread.store(thread_, std::memory_order_relaxed);
    answer.message_count.store(static_cast<uint32_t>(tail_ - first_), std::memory_order_relaxed);
    answer.id.store(request_, std::memory_order_release);
    first_ = tail_;
  }

private:
  // Lets the wrapper take the messages of an unfinished request.
  void WaitForSpace() {
    lane_->full_request.store(request_);
    lane_->tail.store(tail_, std::memory_order_release);
    while (tail_ - known_head_ >= Channel::kSlots) {
      Channel::CpuRelax();
      known_head_ = lane_->head.load(std::memory_order_acquire);
    }
  }

  uint32_t thread_ = 0;
  Channel::Lane *lane_ = nullptr;
  uint64_t request_ = 0;    // being answered
  uint64_t first_ = 0;      // its first message
  uint64_t tail_ = 0;       // next slot to write
  uint64_t known_head_ = 0; // messages the wrapper had taken when last checked
};

thread_local Outbox t_outbox;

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
  t_outbox.Push({maker_sequence_id, taker_sequence_id, execution_price, executed_quantity,
                 instrument_id, MessageKind::Trade});
}
} // namespace Telemetry

static_assert(LookAhead::kMaxDistance == Channel::kMaxOutstanding - 1);

bool LookAhead::Peek(size_t distance, Order &order) {
  if (distance == 0 || distance > kMaxDistance)
    return false;
  const uint64_t id = t_outbox.CurrentRequest() + distance;
  Command command{};
  uint32_t instrument = 0;
  return g_channel->RequestSlot(id).Read(id, command, instrument, order) &&
         command == Command::ProcessOrder;
}

namespace {

[[noreturn]] void Fail(const char *what) {
  std::fprintf(stderr, "[Engine] %s\n", what);
  std::_Exit(1);
}

void PushRestingOrders(const ExchangeEngine &engine, uint16_t instrument) {
  for (const Order &o : engine.GetRestingOrders(instrument))
    t_outbox.Push({o.sequence_id, o.price,
                   static_cast<uint64_t>(o.client_id) << 32 |
                       static_cast<uint64_t>(o.side) << 8 | static_cast<uint64_t>(o.type),
                   o.quantity, o.instrument_id, MessageKind::Resting});
}

// Waits until request `id` has been sent, or a later one that reuses its slot.
void WaitForRequest(uint64_t id) {
  static const pid_t parent = getppid();
  const Channel::Request &request = g_channel->RequestSlot(id);
  for (uint32_t spins = 1; request.id.load(std::memory_order_acquire) < id; ++spins) {
    Channel::CpuRelax();
    if (spins % kSpinsBeforeYield == 0) {
      sched_yield();
      if (getppid() != parent) // Orphaned: the runner is gone.
        std::_Exit(0);
    }
  }
}

// Every thread reads every request, and handles the ones that are its own.
void Serve(ExchangeEngine &engine, uint32_t thread) {
  t_outbox.Open(thread);
  const uint32_t threads = engine.Threads();
  Command command{};
  uint32_t instrument = 0;
  Order order{};

  for (uint64_t id = 1;; ++id) {
    WaitForRequest(id);
    if (!g_channel->RequestSlot(id).Read(id, command, instrument, order))
      continue; // The other thread has answered it already.

    // Everything but orders is sent while nothing else is waiting.
    const bool is_order = command == Command::ProcessOrder;
    const uint32_t owner = is_order && threads > 1 ? engine.ThreadFor(order) : 0;
    if (owner >= threads)
      Fail("ThreadFor() named a thread that does not exist");
    if (owner != thread)
      continue;

    t_outbox.StartRequest(id);
    switch (command) {
    case Command::ProcessOrder:
      engine.ProcessOrder(order);
      break;
    case Command::Clear:
      engine.Clear();
      break;
    case Command::GetRestingOrders:
      PushRestingOrders(engine, static_cast<uint16_t>(instrument));
      break;
    case Command::Exit:
      std::_Exit(0);
    }
    t_outbox.FinishRequest();
  }
}

} // namespace

int main() {
  const char *name = std::getenv("HFT_CHANNEL");
  g_channel = Attach(name != nullptr ? name : Channel::kDefaultName);
  if (g_channel == nullptr)
    Fail("Could not attach to the order channel");

  t_outbox.Open(0);
  ExchangeEngine *engine = CreateEngine();
  engine->Init();
  if (engine->Threads() < 1 || engine->Threads() > Channel::kMaxThreads)
    Fail("Threads() must be 1 or 2");
  g_channel->engine_threads.store(engine->Threads());
  t_outbox.FinishRequest(); // Request 0: tells the wrapper that the engine is ready.

  if (engine->Threads() == 2)
    std::thread(Serve, std::ref(*engine), 1).detach();
  Serve(*engine, 0);
}
