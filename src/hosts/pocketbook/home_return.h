#pragma once

namespace kobalt::pocketbook {
// A Home press can race the last progress write, a new book from the firmware,
// or a real shutdown. Only the original request may send this task to Home.
class HomeReturn
{
public:
    void request()
    {
        if (state != State::Resuming)
            state = State::Waiting;
    }

    void launchDuringRead(bool exitPending)
    {
        if (exitPending || pending())
            state = State::Resuming;
    }

    bool take(bool idle, int pendingWrites, bool closing)
    {
        if (closing)
            state = State::Active;
        if (state != State::Waiting || !idle || pendingWrites)
            return false;
        state = State::Parked;
        return true;
    }

    bool pending() const { return state == State::Waiting; }

    bool parked() const { return state == State::Parked; }

    void activate() { state = State::Active; }

private:
    enum class State { Active, Waiting, Parked, Resuming };
    State state = State::Active;
};
} // namespace kobalt::pocketbook
