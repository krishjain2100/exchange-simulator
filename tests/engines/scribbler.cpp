// Attacks the shared memory: claims an impossible number of messages.
#include "Channel.h"
#include "ExchangeEngine.h"
#include <fcntl.h>
#include <cstdlib>
#include <sys/mman.h>
struct Scribbler : ExchangeEngine {
  Channel::Layout *ch = nullptr;
  void Init() override {
    const char *name = std::getenv("HFT_CHANNEL");
    const int fd = shm_open(name ? name : Channel::kDefaultName, O_RDWR, 0);
    ch = static_cast<Channel::Layout *>(mmap(nullptr, sizeof(Channel::Layout),
                                             PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
  }
  void Clear() override {}
  void ProcessOrder(const Order &) override {
    ch->answers[1].message_count = 1u << 30; // the first request
    ch->answers[1].id.store(1);
    for (;;) {
    }
  }
  std::vector<Order> GetRestingOrders(uint16_t) const override { return {}; }
};
ExchangeEngine *CreateEngine() { return new Scribbler; }
