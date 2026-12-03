#include "platform/api/display_refresh.h"
#include "platform/api/loopback.h"
#include <cerrno>

namespace kobalt::platform {
// The desktop Qt backing store coalesces ordinary widget updates. Kobo waveform
// commands have no desktop equivalent; a device-specific adapter can add one.
void requestRefresh(QWidget *, RefreshIntent) { }

void setReaderRefreshWindow(QWidget *) { }

QWidget *readerRefreshWindow()
{
    return nullptr;
}
} // namespace kobalt::platform

namespace kobalt::platform {
// macOS provides loopback. Never attempt Kobo's privileged interface repair.
bool configureLoopback(int *error)
{
    if (error)
        *error = ENOTSUP;
    return false;
}
} // namespace kobalt::platform
