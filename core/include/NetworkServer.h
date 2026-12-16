#pragma once
#include "OrderQueue.h"

// Queues the bots' orders until the worker says on stdin that they are done, then
// closes the queue.
void RunNetworkServer(OrderQueue &queue);
