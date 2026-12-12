#pragma once
#include "navigation_target.h"
#include "engine/engine.h"
#include "support/diagnostics.h"
#include "support/strings.h"

namespace kobalt {
// A foreground render owns its layout request and destination until capture.
// Only this worker job can adopt a prepared document.
struct RenderLayout
{
    QJsonObject requested;
    QSize size;
    int chapterMode;
    bool swapToFull;
    NavigationTarget navigation;

    struct Move
    {
        int from = -1, to = -1;
        qint64 oldImage = 0;
        bool adopted = false;
        bool windowTurned = false;
        int delta = 0;
        QString error;

        // Check the page after capture. A turn into a different chapter
        // starts its own page numbers, so it need not reach `to`.
        int turnDirection(const Engine &engine) const
        {
            return delta && ((engine.page() == to && to != from) || windowTurned) ? delta : 0;
        }
    };

    // Keep callbacks as lambdas until the engine actually needs them.
    // Ordinary turns should not allocate progress or cancellation functions.
    template <typename Progress, typename Current>
    Move apply(Engine &engine, quint64 job, const Progress &progress, const Current &current) const
    {
        const auto before = engine.settingsState();
        const auto oldSize = engine.viewport();
        Move move;
        move.from = engine.page();
        move.oldImage = engine.cachedImageKey(move.from);
        move.to = engine.turnTarget(move.from, navigation.delta);

        // The prepared document may have disappeared since the ready notification.
        // Never load the whole book on a turn. A mismatched spread stays in the
        // chapter too, so no column is skipped or repeated.
        const bool sameLayout = oldSize == size && appearance::same(before, requested);
        NavigationTarget::Handoff handoff;
        if (swapToFull && sameLayout && engine.fullDocumentReady())
            handoff = navigation.prepareHandoff(engine);
        const int mode = handoff.swap ? 0 : chapterMode;
        const bool modeChanged = mode >= 0 && engine.partOfBook() != (mode > 0);
        bool appearanceChanged = false;
        if (modeChanged || !sameLayout) {
            const bool applied = modeChanged
                    ? engine.setChapterMode(mode > 0, appearance::Patch(requested), size, progress,
                                            current)
                    : engine.applyAppearance(appearance::Patch(requested), size, progress);
            if (!applied) {
                if (!handoff.swap) {
                    move.error = strings::get("error.could_not_update_text");
                    return move;
                }
                // Only the switch failed. Continue in the chapter, keeping
                // any numbered jump already made there by prepareHandoff.
                handoff.swap = false;
                diagnostic("full-document-refused", { { "render_id", double(job) } },
                           DiagnosticSeverity::Warning);
            } else {
                appearanceChanged = (modeChanged && !handoff.swap)
                        || !appearance::same(before, engine.settingsState())
                        || oldSize != engine.viewport();
                if (handoff.swap) {
                    move.adopted = true;
                    move.from = engine.page();
                    move.to = engine.turnTarget(move.from, navigation.delta);
                }
            }
        }
        move.windowTurned =
                navigation.apply(engine, handoff, move.to, appearanceChanged, move.error);
        if (!appearanceChanged && navigation.anchor.isEmpty() && qAbs(navigation.delta) == 1)
            move.delta = navigation.delta;
        return move;
    }
};
} // namespace kobalt
