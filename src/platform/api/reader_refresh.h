#pragma once
#include "display_refresh.h"
#include "platform/api/reader_root.h"
#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QPointer>
#include <QRegion>
#include <QWidget>

class QTextEdit;

namespace kobalt::platform {
// Regions are in reader-window coordinates. Both pages contribute so a turn
// away from a picture can refresh the area it occupied.
struct PageRefreshContent
{
    QRegion colourRepairs;
    QRegion monoRepairs;
    bool containsColour = false;

    bool needsFullUpdate(const QRect &screen, bool colour) const
    {
        const auto &regions = colour ? colourRepairs : monoRepairs;
        return regions.intersects(screen) || (colour && containsColour);
    }
};

enum class PageTurnRefresh { None, Standard, Strong };
enum class RefreshHint {
    Animation,
    Progress,
    PageTurn,
    Cleanup,
    PreparingHandoff,
    PreparingWake,
    SleepHandoff,
    SleepCleanPending,
    ExitCleanPending,
    AnnotationDrag,
    KeyboardOwner,
    KeyboardEditorBounds,
    KeyboardBounds,
    NativeKeyboardEditor,
    AnnotationRegions,
    AnnotationRepairs,
    PaletteRegions,
    PaletteRepairs,
    NavigationDismissal,
    NavigationDismissalPlain,
    ControlsOpening,
    PlainControls,
    PartialControls
};

// Sent synchronously to the window or editor. A later paint can replace a hint
// before the adapter consumes it, so observers must read it on notification.
class RefreshHintChange final : public QEvent
{
public:
    explicit RefreshHintChange(RefreshHint hint) : QEvent(eventType()), hint(hint) { }

    static bool is(const QEvent *event, RefreshHint hint)
    {
        return event->type() == eventType()
                && static_cast<const RefreshHintChange *>(event)->hint == hint;
    }

private:
    RefreshHint hint;

    static QEvent::Type eventType()
    {
        static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
        return type;
    }
};

namespace detail {
template <class T, RefreshHint hint>
struct PendingHint
{
    T value{};
    bool assigned = false;

    T replace(QWidget *window, T next)
    {
        // The first assignment of false or zero is observable too.
        const T previous = value;
        if (!assigned || previous != next) {
            value = next;
            assigned = true;
            RefreshHintChange event(hint);
            QCoreApplication::sendEvent(window, &event);
        }
        return previous;
    }
};

// The reader can be embedded in a host window. Only search direct children
// so a host never takes the state of a reader inside it. A plain QObject
// also works in the Qt 5 adapter tests that build without moc.
class WindowRefreshState final : public QObject
{
public:
    static WindowRefreshState *find(const QWidget *window)
    {
        for (auto *child : window->children()) {
            // The palette retires its bounds during child teardown, when
            // slots for already deleted siblings can be null.
            if (!child || child->isWidgetType())
                continue;
            if (auto *state = dynamic_cast<WindowRefreshState *>(child))
                return state;
        }
        return nullptr;
    }

    static WindowRefreshState &ensure(QWidget *window)
    {
        if (auto *state = find(window))
            return *state;
        return *new WindowRefreshState(window);
    }

    PendingHint<bool, RefreshHint::NavigationDismissal> navigationDismissal;
    PendingHint<bool, RefreshHint::NavigationDismissalPlain> navigationDismissalPlain;
    PendingHint<bool, RefreshHint::ControlsOpening> controlsOpening;
    PendingHint<bool, RefreshHint::PlainControls> plainControls;
    PendingHint<QRect, RefreshHint::PartialControls> partialControls;

    PageRefreshContent page;
    PendingHint<int, RefreshHint::Animation> animation;
    PendingHint<QRect, RefreshHint::Progress> progress;
    PendingHint<PageTurnRefresh, RefreshHint::PageTurn> turn;
    PendingHint<bool, RefreshHint::Cleanup> cleanup;
    PendingHint<bool, RefreshHint::PreparingHandoff> preparingHandoff;
    PendingHint<bool, RefreshHint::PreparingWake> preparingWake;
    PendingHint<bool, RefreshHint::SleepHandoff> sleepHandoff;
    PendingHint<bool, RefreshHint::SleepCleanPending> sleepCleanPending;
    PendingHint<bool, RefreshHint::ExitCleanPending> exitCleanPending;
    PendingHint<bool, RefreshHint::AnnotationDrag> annotationDrag;
    // Identity only. QWidget clears guarded pointers before the panel's
    // destroyed signal releases its bounds.
    PendingHint<const QObject *, RefreshHint::KeyboardOwner> keyboardOwner;
    PendingHint<QRect, RefreshHint::KeyboardEditorBounds> keyboardEditorBounds;
    PendingHint<QRect, RefreshHint::KeyboardBounds> keyboardBounds;
    quint64 keyboardRevision = 0;
    QPointer<QTextEdit> noteEditor;
    PendingHint<QRegion, RefreshHint::AnnotationRegions> annotationRegions;
    PendingHint<QRegion, RefreshHint::AnnotationRepairs> annotationRepairs;
    PendingHint<QRegion, RefreshHint::PaletteRegions> paletteRegions;
    PendingHint<QRegion, RefreshHint::PaletteRepairs> paletteRepairs;

private:
    explicit WindowRefreshState(QWidget *window) : QObject(window) { }
};
} // namespace detail

struct HandoffRefresh
{
    bool preparingHandoff, preparingWake, sleepHandoff;
    bool sleepCleanPending, exitCleanPending, sleepCleanAssigned;
};

inline HandoffRefresh handoffRefresh(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    if (!state)
        return {};
    return { state->preparingHandoff.value, state->preparingWake.value,
             state->sleepHandoff.value,     state->sleepCleanPending.value,
             state->exitCleanPending.value, state->sleepCleanPending.assigned };
}

inline void setPreparingHandoff(QWidget *window, bool enabled)
{
    detail::WindowRefreshState::ensure(window).preparingHandoff.replace(window, enabled);
}

inline void setPreparingWake(QWidget *window, bool enabled)
{
    detail::WindowRefreshState::ensure(window).preparingWake.replace(window, enabled);
}

inline void setSleepHandoff(QWidget *window, bool enabled)
{
    detail::WindowRefreshState::ensure(window).sleepHandoff.replace(window, enabled);
}

inline void setSleepCleanPending(QWidget *window, bool enabled)
{
    detail::WindowRefreshState::ensure(window).sleepCleanPending.replace(window, enabled);
}

inline void setExitCleanPending(QWidget *window, bool enabled)
{
    detail::WindowRefreshState::ensure(window).exitCleanPending.replace(window, enabled);
}

inline bool annotationDragging(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state && state->annotationDrag.value;
}

inline void setAnnotationDragging(QWidget *window, bool dragging)
{
    detail::WindowRefreshState::ensure(window).annotationDrag.replace(window, dragging);
}

// Active colour remains eligible for later paints. Repairs accumulate across
// coalesced paints until the adapter submits the affected pixels.
struct AnnotationRefresh
{
    QRegion annotationRegions, annotationRepairs, paletteRegions, paletteRepairs;
};

inline AnnotationRefresh annotationRefresh(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    if (!state)
        return {};
    return { state->annotationRegions.value, state->annotationRepairs.value,
             state->paletteRegions.value, state->paletteRepairs.value };
}

// The page maps both the outgoing and incoming highlights at its current offset.
inline void setAnnotationRegions(QWidget *window, const QRegion &regions, const QRegion &repairs)
{
    auto &state = detail::WindowRefreshState::ensure(window);
    state.annotationRegions.replace(window, regions);
    state.annotationRepairs.replace(window, state.annotationRepairs.value | repairs);
}

// Publish the old and new damage before moving or hiding the palette.
inline void setPaletteRegions(QWidget *window, const QRegion &regions)
{
    auto &state = detail::WindowRefreshState::ensure(window);
    state.paletteRepairs.replace(window,
                                 state.paletteRepairs.value | state.paletteRegions.value | regions);
    state.paletteRegions.replace(window, regions);
}

inline void consumeAnnotationRepairs(QWidget *window, const QRegion &submitted)
{
    auto &state = detail::WindowRefreshState::ensure(window);
    state.annotationRepairs.replace(window, state.annotationRepairs.value - submitted);
    // A synchronous observer can change the palette during the first clear.
    state.paletteRepairs.replace(window, state.paletteRepairs.value - submitted);
}

inline void clearAnnotationRepairs(QWidget *window)
{
    auto &state = detail::WindowRefreshState::ensure(window);
    state.annotationRepairs.replace(window, {});
    state.paletteRepairs.replace(window, {});
}

// Qt may coalesce paints. The latest page replaces the previous content.
// Adapters still need it after takeReaderRefresh consumes the turn hints.
inline void setPageRefreshContent(QWidget *window, const PageRefreshContent &content)
{
    detail::WindowRefreshState::ensure(window).page = content;
}

inline PageRefreshContent pageRefreshContent(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state ? state->page : PageRefreshContent{};
}

inline void setPageRefreshColour(QWidget *window, bool containsColour)
{
    detail::WindowRefreshState::ensure(window).page.containsColour = containsColour;
}

struct ReadingRefreshRequest
{
    RefreshIntent intent;
    PageRefreshContent content;
    PageTurnRefresh pageTurn;
    int animationDirection;
};

inline void requestReadingRefresh(QWidget *page, const ReadingRefreshRequest &request)
{
    requestRefresh(page, request.intent);
    auto *window = readerRoot(page);
    auto &state = detail::WindowRefreshState::ensure(window);
    state.page = request.content;
    state.turn.replace(window, request.pageTurn);
    state.animation.replace(window, request.animationDirection);
}

inline bool hasPageTurnHint(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state && state->turn.assigned;
}

inline bool isPageTurnRefresh(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state && state->turn.value != PageTurnRefresh::None;
}

inline void setPageTurnHint(QWidget *window, PageTurnRefresh turn)
{
    detail::WindowRefreshState::ensure(window).turn.replace(window, turn);
}

inline int refreshAnimationDirection(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state ? state->animation.value : 0;
}

inline void setRefreshAnimation(QWidget *window, int direction)
{
    detail::WindowRefreshState::ensure(window).animation.replace(window, direction);
}

inline void cancelRefreshAnimation(QWidget *window)
{
    setRefreshAnimation(window, 0);
}

inline void setProgressRefresh(QWidget *window, const QRect &damage)
{
    detail::WindowRefreshState::ensure(window).progress.replace(window, damage);
}

// The next eligible reader flush consumes a screen cleanup. The caller
// schedules the paint.
inline void requestScreenCleanup(QWidget *window)
{
    detail::WindowRefreshState::ensure(window).cleanup.replace(window, true);
}

inline bool screenCleanupPending(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state && state->cleanup.value;
}

inline bool takeScreenCleanup(QWidget *window)
{
    return detail::WindowRefreshState::ensure(window).cleanup.replace(window, false);
}

struct ReaderRefresh
{
    int animationDirection;
    QRect progressDamage;
    bool pageTurn;
    bool clean;
    bool strongPageTurn;
};

inline ReaderRefresh takeReaderRefresh(QWidget *window)
{
    // Each clear can notify an observer that publishes a later hint.
    auto &state = detail::WindowRefreshState::ensure(window);
    const int direction = state.animation.replace(window, 0);
    const QRect progressDamage = state.progress.replace(window, {});
    const auto pageTurn = state.turn.replace(window, PageTurnRefresh::None);
    const bool clean = state.cleanup.replace(window, false);
    return { direction, progressDamage, pageTurn != PageTurnRefresh::None, clean,
             pageTurn == PageTurnRefresh::Strong };
}

inline void setNavigationDismissal(QWidget *window, bool dismissed)
{
    detail::WindowRefreshState::ensure(window).navigationDismissal.replace(window, dismissed);
}

inline void setNavigationDismissalPlain(QWidget *window, bool plain)
{
    detail::WindowRefreshState::ensure(window).navigationDismissalPlain.replace(window, plain);
}

inline void setControlsOpening(QWidget *window, bool opening)
{
    detail::WindowRefreshState::ensure(window).controlsOpening.replace(window, opening);
}

inline void setPlainControls(QWidget *window, bool plain)
{
    detail::WindowRefreshState::ensure(window).plainControls.replace(window, plain);
}

inline void setPartialControls(QWidget *window, const QRect &area)
{
    detail::WindowRefreshState::ensure(window).partialControls.replace(window, area);
}

struct ControlsRefresh
{
    bool navigationDismissal, navigationDismissalPlain, opening, plain;
    QRect partial;
};

inline ControlsRefresh controlsRefresh(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    if (!state)
        return {};
    return { state->navigationDismissal.value, state->navigationDismissalPlain.value,
             state->controlsOpening.value, state->plainControls.value,
             state->partialControls.value };
}

struct ControlTransitions
{
    bool navigationDismissal, opening;
};

// Only the transitions are one-shot. Clearing dismissal may synchronously
// publish an opening, and the adapter reads the panel bounds later in the flush.
inline ControlTransitions takeControlTransitions(QWidget *window)
{
    auto &state = detail::WindowRefreshState::ensure(window);
    const bool dismissed = state.navigationDismissal.replace(window, false);
    const bool opening = state.controlsOpening.replace(window, false);
    return { dismissed, opening };
}
} // namespace kobalt::platform
