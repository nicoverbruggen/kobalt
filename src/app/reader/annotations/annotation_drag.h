#pragma once
#include "engine/types.h"
#include <utility>

namespace kobalt::reader {
// One press that selects text or moves a selection handle.
struct AnnotationDrag
{
    // Active: the press moves the selection. AwaitingRelease: the gesture
    // ended at a page boundary before the finger lifted; the release
    // finishes it.
    enum class Phase { Idle, Active, AwaitingRelease };
    // What the press moves. None: a new selection, before its first word.
    // Anchored: the press began on blank paper and stays a page gesture.
    // Start and End: that end of the selection; the page passes them as 0
    // and 1.
    enum class Boundary { None = -1, Anchored = -2, Start = 0, End = 1 };

    Phase phase = Phase::Idle;
    Boundary boundary = Boundary::None;
    // The press began on a selection handle.
    bool handle = false;
    bool saveOnRelease = false;
    // A hit test, range resolution or page turn for this press is running.
    bool requestPending = false;
    // The finger lifted while a request was running.
    bool released = false;
    bool loadingEdges = false;
    quint64 edgeGeneration = 0;
    // The page menu or a hold past the last word requested this adjustment.
    bool pageAction = false;
    // The page turn that this press asked for: -1, 1 or 0 for none.
    int turn = 0;
    kobalt::AnnotationPageEdges edges;
    QPoint point, origin;

    bool active() const { return phase == Phase::Active; }

    // The press moves one end of an existing selection.
    bool movesEnd() const { return boundary == Boundary::Start || boundary == Boundary::End; }

    void begin(Boundary pressed, QPoint at, bool immediate = false)
    {
        phase = Phase::Active;
        requestPending = released = loadingEdges = pageAction = false;
        boundary = pressed;
        handle = movesEnd();
        saveOnRelease = immediate;
        turn = 0;
        edges = {};
        origin = point = at;
    }

    void beginPageAction()
    {
        const bool held = active() && !released;
        begin(Boundary::End, {});
        released = !held;
        pageAction = true;
    }

    bool canRequest() const
    {
        return active() && !requestPending && !turn && (!handle || !edges.first.text.isEmpty());
    }

    // One query runs at a time. Coalesce movement until the latest point
    // has resolved, even when release arrived during an earlier query.
    enum class Next { Wait, Request, Complete };

    Next finishHit(QPoint resolved)
    {
        requestPending = false;
        if (boundary == Boundary::Anchored || resolved != point)
            return Next::Request;
        if (!released)
            return Next::Wait;
        end();
        return Next::Complete;
    }

    void startTurn(int direction)
    {
        turn = direction;
        requestPending = true;
    }

    // A replacement viewport invalidates the queued request. Let its frame
    // request fresh edges even when the previous callback has not run yet.
    bool queueTurnEdges(quint64 generation)
    {
        if (!active() || !turn || (loadingEdges && edgeGeneration == generation))
            return false;
        edgeGeneration = generation;
        loadingEdges = true;
        return true;
    }

    int finishLoadingEdges()
    {
        loadingEdges = requestPending = false;
        return std::exchange(turn, 0);
    }

    void end()
    {
        phase = Phase::Idle;
        requestPending = loadingEdges = false;
        turn = 0;
    }

    // The gesture is complete, but the finger may still be down.
    void endBeforeRelease()
    {
        requestPending = false;
        phase = released ? Phase::Idle : Phase::AwaitingRelease;
    }

    // True once, when the release that a completed gesture waited for arrives.
    bool takeAwaitedRelease()
    {
        if (phase != Phase::AwaitingRelease)
            return false;
        phase = Phase::Idle;
        return true;
    }

    // A range that resolved in reverse order swaps the end being moved.
    void swapEnd()
    {
        if (movesEnd())
            boundary = boundary == Boundary::Start ? Boundary::End : Boundary::Start;
    }
};

} // namespace kobalt::reader
