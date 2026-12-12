#pragma once
#include <QImage>
#include <QRegion>
#include <QWidget>

namespace kobalt {
// The host can inspect the cached strips without copying the page body.
// Damage is page-local. Consume only the part accepted for presentation.
class ReaderRefreshPage : public QWidget
{
public:
    using QWidget::QWidget;
    virtual int topHeight() const = 0;
    virtual int bottomHeight() const = 0;
    virtual qint64 imageKey() const = 0;
    virtual QImage stripSnapshot(bool footer) const = 0;
    virtual QRegion pendingStrongPageTurnDamage() const = 0;
    virtual void consumeStrongPageTurnDamage(const QRegion &damage) = 0;
    virtual bool refreshControlsVisible() const = 0;

    // The rendered body without strips or overlays. Null when unavailable.
    virtual QImage bodyImage() const { return {}; }

    // Match toolbar events even when a rebuild replaces the controls.
    virtual bool isRefreshToolbar(const QObject *) const { return false; }
};
} // namespace kobalt
