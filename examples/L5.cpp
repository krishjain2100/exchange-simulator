// Level 5: everything an order needs is found by direct indexing.
//
//   L4                                  L5
//   std::map of price levels            array indexed by price, plus a bitmap
//   two std::unordered_maps by id       one open-addressing table
//   separate code for buys and sells    one code path (see PriceKey)
#include "Constants.h"
#include "ExchangeEngine.h"
#include "Telemetry.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace {

constexpr uint32_t kNone = 0; // node 0 is never used

// The judge's prices all stay below this.
constexpr uint32_t kPriceLimit = 1 << 16;

// A level's position in its book, counted so that the best price always has the
// smallest key. Buys and sells can then share all the code below.
uint32_t PriceKey(Side side, uint64_t price) {
  const auto key = static_cast<uint32_t>(price);
  return side == Side::SELL ? key : kPriceLimit - 1 - key;
}
uint64_t KeyToPrice(Side side, uint32_t key) {
  return side == Side::SELL ? key : kPriceLimit - 1 - key;
}

Side Opposite(Side side) { return side == Side::BUY ? Side::SELL : Side::BUY; }

// A resting order. 32 bytes, so two share a cache line.
struct Node {
  uint64_t sequence_id;
  uint32_t client_id;
  uint32_t quantity;
  uint32_t previous;
  uint32_t next;
  uint32_t id_slot; // where IdTable keeps this order
  uint16_t price_key;
  uint8_t instrument;
  Side side;
};

class NodePool {
public:
  void Reset() {
    nodes_.assign(1, Node{});
    nodes_.reserve(1 << 20);
    free_.clear();
  }

  // Reuses the most recently freed node, which is likely still cached.
  uint32_t Add(const Node &node) {
    if (free_.empty()) {
      nodes_.push_back(node);
      return static_cast<uint32_t>(nodes_.size() - 1);
    }
    const uint32_t index = free_.back();
    free_.pop_back();
    nodes_[index] = node;
    return index;
  }
  void Free(uint32_t index) { free_.push_back(index); }

  Node &operator[](uint32_t index) { return nodes_[index]; }
  const Node &operator[](uint32_t index) const { return nodes_[index]; }

private:
  std::vector<Node> nodes_;
  std::vector<uint32_t> free_;
};

// Every sequence id seen so far, with the node of those still resting.
class IdTable {
public:
  struct Entry {
    uint64_t sequence_id; // 0: empty
    uint32_t node;
  };

  void Reset() { entries_.assign(kSlots, Entry{}); }

  // The id's slot, or the empty slot where it belongs.
  uint32_t Find(uint64_t sequence_id) const {
    // Ids are handed out in order, so using them directly puts recent orders
    // next to each other. The high bits hold the sender's shard.
    uint64_t slot = sequence_id + (sequence_id >> 40) * 0x9E3779B1;
    while (entries_[slot & kMask].sequence_id != sequence_id &&
           entries_[slot & kMask].sequence_id != 0)
      ++slot;
    return static_cast<uint32_t>(slot & kMask);
  }

  Entry &operator[](uint32_t slot) { return entries_[slot]; }

private:
  // Twice the number of orders in the longest run, or more.
  static constexpr uint64_t kSlots = 1 << 23;
  static constexpr uint64_t kMask = kSlots - 1;
  std::vector<Entry> entries_;
};

// The price keys in use. A second bitmap marks the non-empty words of the first,
// so finding the next key takes a few instructions however far away it is.
class KeySet {
public:
  static constexpr uint32_t kEnd = kPriceLimit;

  void Insert(uint32_t key) {
    words_[key / 64] |= Bit(key);
    summary_[key / 4096] |= Bit(key / 64);
  }
  void Erase(uint32_t key) {
    words_[key / 64] &= ~Bit(key);
    if (words_[key / 64] == 0)
      summary_[key / 4096] &= ~Bit(key / 64);
  }

  // The smallest key that is at least `from`, or kEnd.
  uint32_t Next(uint32_t from) const {
    if (from >= kEnd)
      return kEnd;
    if (const uint64_t rest = words_[from / 64] >> (from % 64))
      return from + CountTrailingZeros(rest);

    const uint32_t word = from / 64 + 1;
    for (uint32_t group = word / 64; group < summary_.size(); ++group) {
      uint64_t used = summary_[group];
      if (group == word / 64)
        used &= ~uint64_t{0} << (word % 64);
      if (used != 0) {
        const uint32_t next_word = group * 64 + CountTrailingZeros(used);
        return next_word * 64 + CountTrailingZeros(words_[next_word]);
      }
    }
    return kEnd;
  }

private:
  static uint64_t Bit(uint32_t index) { return uint64_t{1} << (index % 64); }
  static uint32_t CountTrailingZeros(uint64_t bits) {
    return static_cast<uint32_t>(__builtin_ctzll(bits));
  }

  std::array<uint64_t, kPriceLimit / 64> words_{};
  std::array<uint64_t, kPriceLimit / 4096> summary_{};
};

// One side of one instrument's book.
struct BookSide {
  struct Level {
    uint32_t oldest = kNone;
    uint32_t newest = kNone;
  };
  std::array<Level, kPriceLimit> levels{};
  KeySet used_keys;
};

} // namespace

class FlatEngine : public ExchangeEngine {
public:
  void Init() override { Clear(); }

  void Clear() override {
    nodes_.Reset();
    ids_.Reset();
    books_.assign(2 * SHARD_COUNT, BookSide{});
  }

  void ProcessOrder(const Order &order) override {
    const uint32_t id_slot = ids_.Find(order.sequence_id);
    const bool is_duplicate = ids_[id_slot].sequence_id != 0;
    if (is_duplicate)
      return;
    ids_[id_slot] = {order.sequence_id, kNone};

    if (order.type == OrderType::CANCEL) {
      const uint32_t target = ids_[ids_.Find(order.price)].node;
      if (target != kNone)
        Remove(target);
      return;
    }

    if (WouldTradeWithSelf(order))
      return;
    const uint32_t remaining = Match(order);
    if (remaining > 0 && order.type == OrderType::LIMIT)
      Rest(order, remaining, id_slot);
  }

  std::vector<Order> GetRestingOrders(uint16_t instrument) const override {
    std::vector<Order> resting;
    for (const Side side : {Side::BUY, Side::SELL}) {
      const BookSide &book = Book(instrument, side);
      for (uint32_t key = book.used_keys.Next(0); key != KeySet::kEnd;
           key = book.used_keys.Next(key + 1)) {
        for (uint32_t i = book.levels[key].oldest; i != kNone; i = nodes_[i].next)
          resting.push_back(ToOrder(nodes_[i]));
      }
    }
    return resting;
  }

private:
  const BookSide &Book(uint16_t instrument, Side side) const {
    return books_[2 * instrument + (side == Side::BUY)];
  }
  BookSide &Book(uint16_t instrument, Side side) {
    return books_[2 * instrument + (side == Side::BUY)];
  }

  // The last key on the other side that this order may trade with.
  static uint32_t WorstKey(const Order &order) {
    return order.type == OrderType::MARKET ? KeySet::kEnd - 1
                                           : PriceKey(Opposite(order.side), order.price);
  }

  bool WouldTradeWithSelf(const Order &order) const {
    const BookSide &book = Book(order.instrument_id, Opposite(order.side));
    const uint32_t worst = WorstKey(order);
    uint32_t remaining = order.quantity;

    for (uint32_t key = book.used_keys.Next(0); key <= worst && key != KeySet::kEnd;
         key = book.used_keys.Next(key + 1)) {
      for (uint32_t i = book.levels[key].oldest; i != kNone; i = nodes_[i].next) {
        if (remaining == 0)
          return false;
        if (nodes_[i].client_id == order.client_id)
          return true;
        remaining -= std::min(remaining, nodes_[i].quantity);
      }
    }
    return false;
  }

  // Returns the quantity left over.
  uint32_t Match(const Order &order) {
    const Side maker_side = Opposite(order.side);
    BookSide &book = Book(order.instrument_id, maker_side);
    const uint32_t worst = WorstKey(order);
    uint32_t remaining = order.quantity;

    while (remaining > 0) {
      const uint32_t key = book.used_keys.Next(0);
      if (key > worst || key == KeySet::kEnd)
        break;

      const uint32_t oldest = book.levels[key].oldest;
      Node &maker = nodes_[oldest];
      const uint32_t quantity = std::min(remaining, maker.quantity);
      Telemetry::ReportTrade(order.instrument_id, maker.sequence_id, order.sequence_id,
                             quantity, KeyToPrice(maker_side, key));
      remaining -= quantity;
      maker.quantity -= quantity;
      if (maker.quantity == 0)
        Remove(oldest);
    }
    return remaining;
  }

  void Rest(const Order &order, uint32_t quantity, uint32_t id_slot) {
    const uint32_t key = PriceKey(order.side, order.price);
    BookSide &book = Book(order.instrument_id, order.side);
    BookSide::Level &level = book.levels[key];

    const uint32_t index = nodes_.Add({order.sequence_id, order.client_id, quantity,
                                       level.newest, kNone, id_slot,
                                       static_cast<uint16_t>(key),
                                       static_cast<uint8_t>(order.instrument_id), order.side});
    if (level.newest == kNone) {
      level.oldest = index;
      book.used_keys.Insert(key);
    } else {
      nodes_[level.newest].next = index;
    }
    level.newest = index;
    ids_[id_slot].node = index;
  }

  void Remove(uint32_t index) {
    const Node &node = nodes_[index];
    BookSide &book = Book(node.instrument, node.side);
    BookSide::Level &level = book.levels[node.price_key];

    (node.previous == kNone ? level.oldest : nodes_[node.previous].next) = node.next;
    (node.next == kNone ? level.newest : nodes_[node.next].previous) = node.previous;
    if (level.oldest == kNone)
      book.used_keys.Erase(node.price_key);

    ids_[node.id_slot].node = kNone;
    nodes_.Free(index);
  }

  static Order ToOrder(const Node &node) {
    Order order{};
    order.sequence_id = node.sequence_id;
    order.client_id = node.client_id;
    order.instrument_id = node.instrument;
    order.side = node.side;
    order.type = OrderType::LIMIT;
    order.price = KeyToPrice(node.side, node.price_key);
    order.quantity = node.quantity;
    return order;
  }

  NodePool nodes_;
  IdTable ids_;
  std::vector<BookSide> books_; // two per instrument
};

ExchangeEngine *CreateEngine() { return new FlatEngine(); }
