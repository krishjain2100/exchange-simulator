#pragma once
#include "Order.h"
#include <cstddef>

// Contestant API, optional: the orders waiting behind the current one. Call it
// from inside ProcessOrder(), for example to load data that an order will need
// before its turn comes.
namespace LookAhead {

// At most this many orders wait.
constexpr size_t kMaxDistance = 63;

// Copies the order `distance` places after the current one, so 1 is the next.
// False if no order is waiting there, which is always so in the correctness
// phase. With two threads, the order may be one for the other thread.
bool Peek(size_t distance, Order &order);

} // namespace LookAhead
