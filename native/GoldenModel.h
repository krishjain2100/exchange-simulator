#pragma once
#include "Constants.h"
#include "Order.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct Trade {
  uint64_t maker_id;
  uint64_t taker_id;
  uint32_t quantity;
  uint64_t price;
};

// Reference matching engine. Written to be obviously correct, not fast.
class GoldenModel {
public:
  void ProcessOrder(const Order &order) {
    if (order.instrument_id < 1 || order.instrument_id > NUM_INSTRUMENTS)
      return;
    const bool is_duplicate = !seen_sequences_.insert(order.sequence_id).second;
    if (is_duplicate)
      return;

    if (order.type == OrderType::CANCEL) {
      Cancel(order.price); // A cancel carries its target's sequence id here.
      return;
    }

    Book &book = books_[order.instrument_id];
    if (order.side == Side::BUY)
      MatchThenRest(order, book.asks, book.bids);
    else
      MatchThenRest(order, book.bids, book.asks);
  }

  const std::vector<Trade> &Trades(int instrument) const { return trades_[instrument]; }

  std::vector<Order> RestingOrders(int instrument) const {
    std::vector<Order> resting;
    for (const auto &[price, level] : books_[instrument].bids)
      resting.insert(resting.end(), level.begin(), level.end());
    for (const auto &[price, level] : books_[instrument].asks)
      resting.insert(resting.end(), level.begin(), level.end());
    return resting;
  }

private:
  using Level = std::list<Order>; // oldest order first
  using Bids = std::map<uint64_t, Level, std::greater<>>;
  using Asks = std::map<uint64_t, Level, std::less<>>;

  struct Book {
    Bids bids;
    Asks asks;
  };

  struct Location {
    uint16_t instrument;
    Side side;
    uint64_t price;
    Level::iterator position;
  };

  static bool Crosses(const Order &taker, uint64_t resting_price) {
    if (taker.type == OrderType::MARKET)
      return true;
    return taker.side == Side::BUY ? taker.price >= resting_price
                                   : taker.price <= resting_price;
  }

  // `opposite` and `own` are ordered best price first.
  template <typename Opposite, typename Own>
  void MatchThenRest(Order taker, Opposite &opposite, Own &own) {
    if (WouldTradeWithSelf(taker, opposite))
      return;

    auto level = opposite.begin();
    while (taker.quantity > 0 && level != opposite.end() && Crosses(taker, level->first)) {
      FillAgainstLevel(taker, level->second);
      level = level->second.empty() ? opposite.erase(level) : std::next(level);
    }

    if (taker.quantity > 0 && taker.type == OrderType::LIMIT) {
      Level &queue = own[taker.price];
      queue.push_back(taker);
      locations_[taker.sequence_id] = {taker.instrument_id, taker.side, taker.price,
                                       std::prev(queue.end())};
    }
  }

  // True if filling the order would reach a resting order from the same client.
  template <typename Opposite>
  static bool WouldTradeWithSelf(const Order &taker, const Opposite &opposite) {
    uint32_t remaining = taker.quantity;
    for (const auto &[price, level] : opposite) {
      if (!Crosses(taker, price))
        return false;
      for (const Order &maker : level) {
        if (remaining == 0)
          return false;
        if (maker.client_id == taker.client_id)
          return true;
        remaining -= std::min(remaining, maker.quantity);
      }
    }
    return false;
  }

  void FillAgainstLevel(Order &taker, Level &level) {
    while (taker.quantity > 0 && !level.empty()) {
      Order &maker = level.front();
      const uint32_t quantity = std::min(taker.quantity, maker.quantity);
      trades_[taker.instrument_id].push_back(
          {maker.sequence_id, taker.sequence_id, quantity, maker.price});

      taker.quantity -= quantity;
      maker.quantity -= quantity;
      if (maker.quantity == 0) {
        locations_.erase(maker.sequence_id);
        level.pop_front();
      }
    }
  }

  void Cancel(uint64_t target_id) {
    const auto found = locations_.find(target_id);
    if (found == locations_.end())
      return;

    const Location &location = found->second;
    Book &book = books_[location.instrument];
    if (location.side == Side::BUY)
      RemoveFromBook(book.bids, location);
    else
      RemoveFromBook(book.asks, location);
    locations_.erase(found);
  }

  template <typename Levels>
  static void RemoveFromBook(Levels &levels, const Location &location) {
    const auto level = levels.find(location.price);
    level->second.erase(location.position);
    if (level->second.empty())
      levels.erase(level);
  }

  std::array<Book, SHARD_COUNT> books_;
  std::array<std::vector<Trade>, SHARD_COUNT> trades_;
  std::unordered_map<uint64_t, Location> locations_;
  std::unordered_set<uint64_t> seen_sequences_;
};
