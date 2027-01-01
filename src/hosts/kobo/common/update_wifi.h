#pragma once
#include <atomic>

namespace kobalt {
// The updater and book transfers use their own Qt sockets. Kobalt's Wi-Fi
// cleanup must leave the radio alone until every user has released it.
// Updates can be destroyed on a worker after the requesting window closes.
class UpdateWifiUse
{
public:
    UpdateWifiUse() { ++jobs; }

    ~UpdateWifiUse() { --jobs; }

    UpdateWifiUse(const UpdateWifiUse &) = delete;
    UpdateWifiUse &operator=(const UpdateWifiUse &) = delete;

    static bool active() { return jobs.load() != 0; }

private:
    inline static std::atomic<unsigned> jobs{ 0 };
};
} // namespace kobalt
