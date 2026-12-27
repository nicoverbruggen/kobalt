#pragma once
#include "update_channel.h"
#include <QString>
#include <functional>

namespace kobalt {
// The host checks the release and supplies an install action only when it
// has verified the release. The reader calls it after a second, explicit tap.
// The host supplies the offer message, including any host-specific installation instructions.
// Empty status and no install action dismiss a manual check for a host dialog.
using UpdateOffer = std::function<void(QString versionOrStatus, std::function<void()> install)>;

struct UpdateChannelPreference
{
    std::function<UpdateChannel()> read;
    std::function<void(UpdateChannel)> write;
    std::function<bool()> automatic;
    std::function<void(bool)> setAutomatic;
    bool trial = false;
};

enum class UpdateCheckMode { Manual, Automatic };
using CheckForUpdate = std::function<void(UpdateChannel, UpdateCheckMode, UpdateOffer)>;
} // namespace kobalt
