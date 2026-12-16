#pragma once
#include <atomic>

namespace kobalt {
// The updater uses its own Qt network manager. Nickel's idle clock does
// not see those requests. Jobs are queued on the GUI thread and destroyed
// on a worker, even if the window that requested the update has gone away.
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
