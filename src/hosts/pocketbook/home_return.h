#pragma once

namespace kobalt::pocketbook {
// A Home press can race the last progress write, a new book from the firmware,
// or a real shutdown. Only the original request may send this task to Home.
class HomeReturn
{
public:
    // A cold opening can be cancelled back to its source. Once a reader
    // has opened, including a Recent switch, use the applied preference.
    enum class Origin { PocketBook, Library, Reader };

    void setOrigin(Origin value) { origin = value; }

    bool toLibrary(bool enabled) const
    {
        return origin == Origin::Reader ? enabled : origin == Origin::Library;
    }

    void request(bool keepBook = false)
    {
        if (state != State::Resuming)
            state = keepBook ? State::WaitingForPublication : State::Waiting;
    }

    void launchDuringRead(bool exitPending)
    {
        if (exitPending || pending())
            state = State::Resuming;
    }

    bool take(bool idle, int pendingWrites, bool closing, bool live = false)
    {
        if (closing)
            state = State::Active;
        const bool ready = (state == State::Waiting && idle)
                || (state == State::WaitingForPublication && live);
        if (!ready || pendingWrites)
            return false;
        state = State::Parked;
        return true;
    }

    bool pending() const
    {
        return state == State::Waiting || state == State::WaitingForPublication;
    }

    bool parked() const { return state == State::Parked; }

    void activate() { state = State::Active; }

private:
    enum class State { Active, Waiting, WaitingForPublication, Parked, Resuming };
    State state = State::Active;
    Origin origin = Origin::PocketBook;
};
} // namespace kobalt::pocketbook
