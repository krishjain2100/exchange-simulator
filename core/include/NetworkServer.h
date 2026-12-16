#pragma once
#include "OrderQueue.h"

// Queues the bots' orders until the poison pill arrives, then closes the queue.
void RunNetworkServer(OrderQueue &queue);
