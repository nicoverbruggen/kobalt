#pragma once
#include "display_refresh.h"
#include "platform/api/reader_root.h"
#include <QRegion>
#include <QVariant>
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

// Qt may coalesce paints. The latest page supplies the content and animation
// hints, while a screen cleanup stays pending until the reader flush accepts it.
// Store the hints on the window so they follow its lifetime.
inline void setPageRefreshContent(QWidget *window, const PageRefreshContent &content)
{
    window->setProperty("reader_image_repairs", QVariant::fromValue(content.colourRepairs));
    window->setProperty("reader_mono_repairs", QVariant::fromValue(content.monoRepairs));
    window->setProperty("reader_colour_regions", content.containsColour);
}

inline PageRefreshContent pageRefreshContent(const QWidget *window)
{
    return { window->property("reader_image_repairs").value<QRegion>(),
             window->property("reader_mono_repairs").value<QRegion>(),
             window->property("reader_colour_regions").toBool() };
}

inline void setPageRefreshColour(QWidget *window, bool containsColour)
{
    window->setProperty("reader_colour_regions", containsColour);
}

enum class PageTurnRefresh { None, Standard, Strong };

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
    setPageRefreshContent(window, request.content);
    window->setProperty("reader_page_turn", int(request.pageTurn));
    window->setProperty("reader_animation_direction", request.animationDirection);
}

inline bool isPageTurnRefresh(const QWidget *window)
{
    return window->property("reader_page_turn").toBool();
}

inline void cancelRefreshAnimation(QWidget *window)
{
    window->setProperty("reader_animation_direction", 0);
}

inline void setProgressRefresh(QWidget *window, const QRect &damage)
{
    window->setProperty("reader_progress_update", damage);
}

// The next eligible reader flush consumes a screen cleanup. The caller
// schedules the paint.
inline void requestScreenCleanup(QWidget *window)
{
    window->setProperty("reader_full_flash", true);
}

inline bool screenCleanupPending(const QWidget *window)
{
    return window->property("reader_full_flash").toBool();
}

inline bool takeScreenCleanup(QWidget *window)
{
    const bool clean = screenCleanupPending(window);
    window->setProperty("reader_full_flash", false);
    return clean;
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
    const int direction = window->property("reader_animation_direction").toInt();
    cancelRefreshAnimation(window);
    const QRect progressDamage = window->property("reader_progress_update").toRect();
    setProgressRefresh(window, {});
    const auto pageTurn = PageTurnRefresh(window->property("reader_page_turn").toInt());
    window->setProperty("reader_page_turn", false);
    return { direction, progressDamage, pageTurn != PageTurnRefresh::None,
             takeScreenCleanup(window), pageTurn == PageTurnRefresh::Strong };
}
} // namespace kobalt::platform
