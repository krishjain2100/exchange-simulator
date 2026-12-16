// Phase 1 load: many bots trading at once, each on its own connection.
//
// Usage: bot_fleet <host> <port> [bots] [shard] [shards]
// The bots can be split over several processes ("shards") on different machines.
#include "Constants.h"
#include "Order.h"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kLoadDuration = 5s;
constexpr int kConnectAttempts = 5;

constexpr uint64_t kBasePrice = 10000;
constexpr uint64_t kTick = 2;
constexpr int kQuoteLevels = 10;
constexpr int kLayerLevels = 35;
constexpr int kUnpaced = 0;

struct FleetOptions {
  std::string host = "127.0.0.1";
  uint16_t port = 8080;
  int bots = 0;
  int shard = 0;
  int shards = 1;
};

FleetOptions g_options;
// How many copies of each bot exist across all shards. The fleet's total order
// rate is fixed, so each copy sends only its share.
int g_copies = 1;

std::atomic<bool> g_stop{false};
std::atomic<uint64_t> g_next_sequence{1};
std::atomic<uint64_t> g_orders_sent{0};
std::atomic<bool> g_connection_dropped{false};

uint64_t MidPrice(uint16_t instrument) { return kBasePrice * instrument; }

int Connect() {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(g_options.port);
  if (inet_pton(AF_INET, g_options.host.c_str(), &address.sin_addr) != 1)
    return -1;

  for (int attempt = 0; attempt < kConnectAttempts; ++attempt) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0)
      return fd;
    if (fd >= 0)
      close(fd);
    std::this_thread::sleep_for(100ms);
  }
  return -1;
}

struct SentOrder {
  uint64_t sequence_id;
  uint16_t instrument;
  Side side;
};

// One bot's connection, identity, random numbers and pacing.
class Session {
public:
  // `fleet_rate` is the orders per second for all copies of this bot together.
  Session(uint32_t client_id, int fleet_rate)
      : fd_(Connect()), client_id_(client_id), rng_(std::random_device{}()),
        interval_(fleet_rate == kUnpaced ? 0ns
                                         : std::chrono::nanoseconds(1s) * g_copies / fleet_rate) {}
  ~Session() {
    if (fd_ >= 0)
      close(fd_);
  }
  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;

  bool IsConnected() const { return fd_ >= 0; }
  bool Running() const { return !g_stop.load(std::memory_order_relaxed); }
  uint32_t ClientId() const { return client_id_; }

  SentOrder Limit(uint16_t instrument, Side side, uint64_t price, uint32_t quantity) {
    const Order order = NewOrder(OrderType::LIMIT, instrument, side, price, quantity);
    Send(order);
    return {order.sequence_id, instrument, side};
  }

  void Market(uint16_t instrument, Side side, uint32_t quantity) {
    Send(NewOrder(OrderType::MARKET, instrument, side, MidPrice(instrument), quantity));
  }

  void Cancel(const SentOrder &target) {
    Send(NewOrder(OrderType::CANCEL, target.instrument, target.side, target.sequence_id, 0));
  }

  // Sends the same order twice. Engines must drop the second one.
  void DuplicateLimit(uint16_t instrument, Side side, uint64_t price, uint32_t quantity) {
    const Order order = NewOrder(OrderType::LIMIT, instrument, side, price, quantity);
    Send(order);
    Send(order);
  }

  // Uniform in [low, high].
  uint64_t Random(uint64_t low, uint64_t high) {
    return std::uniform_int_distribution<uint64_t>(low, high)(rng_);
  }
  bool OneIn(uint64_t n) { return Random(1, n) == 1; }
  Side RandomSide() { return OneIn(2) ? Side::BUY : Side::SELL; }
  uint16_t RandomInstrument() { return static_cast<uint16_t>(Random(1, NUM_INSTRUMENTS)); }

private:
  Order NewOrder(OrderType type, uint16_t instrument, Side side, uint64_t price,
                 uint32_t quantity) {
    Order order{};
    order.sequence_id = g_next_sequence.fetch_add(1, std::memory_order_relaxed);
    order.client_id = client_id_;
    order.instrument_id = instrument;
    order.type = type;
    order.side = side;
    order.price = price;
    order.quantity = quantity;
    return order;
  }

  void Send(const Order &order) {
    if (g_connection_dropped.load(std::memory_order_relaxed))
      return;
    if (send(fd_, &order, sizeof(order), 0) != static_cast<ssize_t>(sizeof(order))) {
      // The engine hung up. The run is lost, so stop every bot.
      g_connection_dropped.store(true);
      g_stop.store(true);
      return;
    }
    g_orders_sent.fetch_add(1, std::memory_order_relaxed);
    Pace();
  }

  void Pace() {
    next_send_ += interval_;
    const auto now = Clock::now();
    if (next_send_ > now + 1ms)
      std::this_thread::sleep_until(next_send_);
    else if (now > next_send_ + 100ms)
      next_send_ = now; // Too far behind to catch up without a burst.
  }

  int fd_;
  uint32_t client_id_;
  std::mt19937_64 rng_;
  std::chrono::nanoseconds interval_;
  Clock::time_point next_send_; // set by the first order
};

// --- Bots --------------------------------------------------------------------

// Keeps a ladder of bids and asks around a drifting price.
void MarketMaker(Session &session) {
  const auto instrument = static_cast<uint16_t>(session.ClientId() % 10);
  uint64_t mid = MidPrice(instrument);
  std::vector<SentOrder> resting;
  auto last_refresh = Clock::now();

  while (session.Running()) {
    if (Clock::now() - last_refresh > 1s) {
      for (const SentOrder &order : resting)
        session.Cancel(order);
      resting.clear();
      last_refresh = Clock::now();
    }
    for (int level = 1; level <= kQuoteLevels && session.Running(); ++level) {
      const uint64_t offset = level * kTick;
      const auto quantity = static_cast<uint32_t>(10 + (kQuoteLevels - level) * 5);
      resting.push_back(session.Limit(instrument, Side::BUY, mid - offset, quantity));
      resting.push_back(session.Limit(instrument, Side::SELL, mid + offset, quantity));
    }
    const uint64_t drift = session.Random(0, 2) * kTick;
    mid = session.OneIn(2) ? mid + drift : std::max(mid - drift, kBasePrice / 2);
  }
}

// Crosses the spread, sometimes with a market order that sweeps many levels.
void AggressiveTaker(Session &session) {
  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    const uint64_t mid = MidPrice(instrument);
    if (session.OneIn(4)) {
      session.Market(instrument, Side::BUY, 500);
      session.Market(instrument, Side::SELL, 500);
    } else {
      session.Limit(instrument, Side::BUY, mid + kTick + 1, 10);
      session.Limit(instrument, Side::SELL, mid - kTick - 1, 10);
    }
  }
}

// Cancels orders that never existed, that exist, and that are already gone.
void CancelSpammer(Session &session) {
  constexpr uint64_t kUnusedSequence = 1ULL << 60;
  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    session.Cancel({kUnusedSequence + session.Random(0, 1'000'000), instrument, Side::BUY});

    const SentOrder order =
        session.Limit(instrument, Side::BUY, MidPrice(instrument) - 200, 1);
    session.Cancel(order);
    if (session.OneIn(8))
      session.Cancel(order);
  }
}

// Tries to trade with itself, which engines must refuse.
void WashTrader(Session &session) {
  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    const uint64_t mid = MidPrice(instrument);
    const SentOrder bid = session.Limit(instrument, Side::BUY, mid, 10);
    session.Limit(instrument, Side::SELL, mid - 1, 10);
    session.Cancel(bid);
  }
}

// Sends orders far from the market, with the occasional duplicate.
void Flooder(Session &session) {
  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    const Side side = session.RandomSide();
    const uint64_t price = session.Random(1000, 5000);
    if (session.OneIn(32))
      session.DuplicateLimit(instrument, side, price, 1);
    else
      session.Limit(instrument, side, price, 1);
  }
}

// Stacks many price levels and cancels old ones in bulk.
void Layerer(Session &session) {
  std::vector<SentOrder> resting;
  auto last_cancel = Clock::now();

  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    const uint64_t mid = MidPrice(instrument);
    for (int level = 1; level <= kLayerLevels && session.Running(); ++level) {
      const uint64_t offset = level * kTick * 2;
      resting.push_back(session.Limit(instrument, Side::BUY, mid - offset, 1));
      resting.push_back(session.Limit(instrument, Side::SELL, mid + offset, 1));
    }
    if (Clock::now() - last_cancel > 1s) {
      const auto oldest_fifth = resting.begin() + static_cast<std::ptrdiff_t>(resting.size() / 5);
      std::for_each(resting.begin(), oldest_fifth,
                    [&](const SentOrder &order) { session.Cancel(order); });
      resting.erase(resting.begin(), oldest_fifth);
      last_cancel = Clock::now();
    }
  }
}

// Places and cancels the same quote over and over, one tick further each time.
void HotQuoter(Session &session) {
  while (session.Running()) {
    const uint16_t instrument = session.RandomInstrument();
    const uint64_t mid = MidPrice(instrument);
    const Side side = session.RandomSide();
    for (int step = 1; step <= 4; ++step) {
      const uint64_t price = side == Side::BUY ? mid - step * kTick : mid + step * kTick;
      session.Cancel(session.Limit(instrument, side, price, 5));
    }
  }
}

// Stays quiet, then sends several hundred orders as fast as possible.
void BurstInjector(Session &session) {
  while (session.Running()) {
    std::this_thread::sleep_for(40ms);
    const uint64_t burst = std::max<uint64_t>(1, session.Random(400, 800) / g_copies);
    for (uint64_t i = 0; i < burst && session.Running(); ++i) {
      const uint16_t instrument = session.RandomInstrument();
      const uint64_t price = MidPrice(instrument) + session.Random(0, 19) * kTick;
      session.Limit(instrument, session.RandomSide(), price, 1);
    }
  }
}

// --- Fleet -------------------------------------------------------------------

struct BotKind {
  void (*trade)(Session &session);
  int fleet_rate; // orders per second for all copies together
  uint32_t client_base;
  uint32_t count;
};

constexpr BotKind kBotKinds[] = {
    {MarketMaker, 9000, 100, NUM_INSTRUMENTS}, // client id % 10 picks the instrument
    {MarketMaker, 9000, 200, NUM_INSTRUMENTS},
    {AggressiveTaker, 7000, 300, 4},
    {CancelSpammer, 7000, 400, 4},
    {WashTrader, 5000, 500, 2},
    {Flooder, 10000, 600, 4},
    {Layerer, 7000, 700, 4},
    {HotQuoter, 9000, 800, 4},
    {BurstInjector, kUnpaced, 900, 4},
};
constexpr uint32_t kClientsPerCopy = 1000;

int BotsPerCopy() {
  int total = 0;
  for (const BotKind &kind : kBotKinds)
    total += static_cast<int>(kind.count);
  return total;
}

struct Bot {
  void (*trade)(Session &session);
  std::unique_ptr<Session> session;
};

// One at a time: a thousand simultaneous connects overflow accept queues on the
// way to the engine.
std::vector<Bot> ConnectBots(int copies) {
  std::vector<Bot> bots;
  for (int copy = 0; copy < copies; ++copy) {
    const uint32_t first_client =
        static_cast<uint32_t>(g_options.shard * copies + copy) * kClientsPerCopy;
    for (const BotKind &kind : kBotKinds) {
      for (uint32_t i = 1; i <= kind.count; ++i) {
        const uint32_t client_id = first_client + kind.client_base + i;
        bots.push_back({kind.trade, std::make_unique<Session>(client_id, kind.fleet_rate)});
      }
    }
  }
  return bots;
}

void TradeTogether(const std::vector<Bot> &bots) {
  std::vector<std::thread> threads;
  for (const Bot &bot : bots)
    threads.emplace_back(bot.trade, std::ref(*bot.session));

  std::this_thread::sleep_for(kLoadDuration);
  g_stop.store(true);
  for (std::thread &thread : threads)
    thread.join();
}

FleetOptions ParseOptions(int argc, char **argv) {
  FleetOptions options;
  if (argc > 2) {
    options.host = argv[1];
    options.port = static_cast<uint16_t>(std::stoi(argv[2]));
  }
  if (argc > 3)
    options.bots = std::stoi(argv[3]);
  if (argc > 5) {
    options.shard = std::stoi(argv[4]);
    options.shards = std::max(1, std::stoi(argv[5]));
  }
  return options;
}

} // namespace

int main(int argc, char **argv) {
  std::signal(SIGPIPE, SIG_IGN);
  g_options = ParseOptions(argc, argv);

  const int copies_here = std::max(1, g_options.bots / (BotsPerCopy() * g_options.shards));
  g_copies = copies_here * g_options.shards;
  // Each shard numbers its orders from its own range.
  g_next_sequence.store((static_cast<uint64_t>(g_options.shard) << 40) + 1);

  std::cout << "[Fleet] Shard " << g_options.shard + 1 << "/" << g_options.shards << ": "
            << copies_here * BotsPerCopy() << " bots → " << g_options.host << ":"
            << g_options.port << std::endl;

  const std::vector<Bot> bots = ConnectBots(copies_here);
  const auto connect_failures = std::count_if(
      bots.begin(), bots.end(), [](const Bot &bot) { return !bot.session->IsConnected(); });
  if (connect_failures == 0)
    TradeTogether(bots);

  // Parsed by bot_worker.js.
  std::cout << "[Fleet] Result: sent=" << g_orders_sent.load()
            << " connect_failures=" << connect_failures
            << " dropped=" << g_connection_dropped.load() << std::endl;
  return 0;
}
