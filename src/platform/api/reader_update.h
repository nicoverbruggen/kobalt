#pragma once
#include "update_channel.h"
#include <QString>
#include <functional>

namespace kobalt {
// The host checks the release and supplies an install action only when it
// has verified the release. The reader calls it after a second, explicit tap.
using UpdateOffer = std::function<void(QString label, std::function<void()> install)>;

struct UpdateChannelPreference
{
    std::function<UpdateChannel()> read;
    std::function<void(UpdateChannel)> write;
};

using CheckForUpdate = std::function<void(UpdateChannel, UpdateOffer)>;
} // namespace kobalt
