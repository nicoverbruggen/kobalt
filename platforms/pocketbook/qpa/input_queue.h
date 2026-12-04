#pragma once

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
} // namespace pocketbook
