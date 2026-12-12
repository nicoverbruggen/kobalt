#pragma once
#include "display_refresh.h"
#include "platform/api/reader_root.h"
#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QRegion>
#include <QWidget>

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
enum class RefreshHint { Animation, Progress, PageTurn, Cleanup };

// Sent synchronously to the reader window. A later paint can replace a hint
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
            if (child->isWidgetType())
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

    PageRefreshContent page;
    PendingHint<int, RefreshHint::Animation> animation;
    PendingHint<QRect, RefreshHint::Progress> progress;
    PendingHint<PageTurnRefresh, RefreshHint::PageTurn> turn;
    PendingHint<bool, RefreshHint::Cleanup> cleanup;

private:
    explicit WindowRefreshState(QWidget *window) : QObject(window) { }
};
} // namespace detail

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
} // namespace kobalt::platform
