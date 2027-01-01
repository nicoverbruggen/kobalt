#pragma once
#include <QString>

namespace kobalt {
class Engine;

// One destination, consumed by a single render on the engine worker.
struct NavigationTarget
{
    QString anchor, noteReference;
    bool keepLayout = false;
    // The entry of chapters() that anchor names, or -1.
    int chapter = -1;
    int delta = 0;
    int page = -1;
    // A part of the whole book to go to, from 0 to 1, or negative.
    double fraction = -1;

    struct Handoff
    {
        bool swap = false;
        bool numbered = false;
        int spread = -1;
    };

    // A numbered jump can already move the chapter before the layout changes.
    Handoff prepareHandoff(Engine &engine) const;
    // Return true for a successful window turn or a move to a prepared spread.
    bool apply(Engine &engine, const Handoff &handoff, int turned, bool appearanceChanged,
               QString &error) const;
};
} // namespace kobalt
