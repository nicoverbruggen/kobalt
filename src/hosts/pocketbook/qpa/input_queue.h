#pragma once
#include <QtGlobal>

namespace pocketbook {
// The PB710 poll returns zero even after dispatch. Observe the callback to
// decide whether another poll is useful. Yield to Qt during a sustained drag.
template <typename Poll, typename OutOfTime>
void drainInput(Poll poll, OutOfTime outOfTime)
{
    for (int count = 0; count < 8; ++count) {
        if (!poll() || outOfTime())
            break;
    }
}

// A firmware step can sleep for 20 ms on the GUI thread, which delays input and
// the next strip of a page turn. Put it off while either needs the thread, but
// not for long: the step also runs firmware timers, power management and task
// messages. A 12-strip sweep takes at least 220 ms and usually starts within
// 250 ms of the last step. The rest leaves room for strips that run late.
inline bool deferFirmwareStep(bool recentInput, bool sweeping, qint64 sinceLastStep)
{
    return (recentInput && sinceLastStep < 250) || (sweeping && sinceLastStep < 600);
}
} // namespace pocketbook
