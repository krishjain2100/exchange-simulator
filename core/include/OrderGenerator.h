#pragma once
#include "Order.h"
#include <cstddef>
#include <cstdint>
#include <vector>

// Random orders for a capacity run, shaped like the traffic of a real market.
std::vector<Order> GenerateOrders(size_t count, uint32_t seed);
