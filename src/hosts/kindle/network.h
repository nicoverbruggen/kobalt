#pragma once

#include "platform/api/sync_network.h"
#include "properties.h"

namespace kobalt::kindle {
bool wifiConnected();

struct NetworkFactories
{
    SyncNetworkFactory sync, dictionary;
};

NetworkFactories networkFactories(Properties::Commands commands,
                                  std::function<bool()> connected = wifiConnected);
} // namespace kobalt::kindle
