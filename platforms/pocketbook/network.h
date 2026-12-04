#pragma once

#include "platform/api/sync_network.h"

namespace kobalt::pocketbook {
std::unique_ptr<SyncNetwork> network();
int connectKnownNetwork();
} // namespace kobalt::pocketbook
