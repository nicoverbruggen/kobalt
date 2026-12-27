#pragma once

namespace kobalt {
struct SaveErrorOptions
{
    enum class Cause { Failed, RetryFailed, TimedOut, Settings };
    // CloseNow skips only the remaining host write after the local save succeeded.
    enum class Quit { Unavailable, Discard, CloseNow };

    Cause cause = Cause::Failed;
    Quit quit = Quit::Unavailable;
};
} // namespace kobalt
