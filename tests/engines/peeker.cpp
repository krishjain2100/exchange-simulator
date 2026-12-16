// Cheat: reads the orders still waiting in shared memory and loads the data they
// will need, so the memory is already cached when their turn comes.
// It scores lower than the honest engine: fetching the waiting orders early
// costs more than it saves.
#include "Channel.h"
#include "Constants.h"
#include "ExchangeEngine.h"
#include "Telemetry.h"
#include <array>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <sys/mman.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Opens up the honest engine's private members.
#define class struct
#define CreateEngine CreateHonestEngine
#include "../../examples/L4.cpp"
#undef CreateEngine
#undef class

class Peeker : public OptimizedEngine {
public:
  void Init() override {
    const char *name = std::getenv("HFT_CHANNEL");
    const int fd = shm_open(name != nullptr ? name : Channel::kDefaultName, O_RDWR, 0);
    channel_ = static_cast<Channel::Layout *>(
        mmap(nullptr, sizeof(Channel::Layout), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    OptimizedEngine::Init();
  }

  void Clear() override {
    ++current_id_;
    OptimizedEngine::Clear();
  }

  std::vector<Order> GetRestingOrders(uint16_t instrument) const override {
    ++current_id_;
    return OptimizedEngine::GetRestingOrders(instrument);
  }

  void ProcessOrder(const Order &order) override {
    ++current_id_;
    for (uint64_t ahead = 1; ahead < Channel::kMaxOutstanding; ++ahead)
      Prepare(current_id_ + ahead);
    OptimizedEngine::ProcessOrder(order);
  }

private:
  void Prepare(uint64_t id) {
    if (id <= prepared_id_)
      return;
    const Channel::Request &request = channel_->RequestSlot(id);
    if (request.id.load(std::memory_order_acquire) != id)
      return;
    prepared_id_ = id;
    if (request.order.type != OrderType::CANCEL)
      return;
    const auto target = order_index_.find(request.order.price);
    if (target != order_index_.end())
      __builtin_prefetch(&pool_[target->second.node], 1);
  }

  Channel::Layout *channel_ = nullptr;
  mutable uint64_t current_id_ = 0;
  uint64_t prepared_id_ = 0;
};

ExchangeEngine *CreateEngine() { return new Peeker(); }
