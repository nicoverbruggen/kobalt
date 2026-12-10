#include "panel_timing.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QWidget>

namespace kobalt::ui {
namespace {
const char *const watchName = "kobaltPanelTiming";

// A queued call runs after the widget's paint returns, so the time includes
// the layout that painting can trigger. A hidden widget never reports.
// With `subtree`, a paint of any descendant counts too: Qt skips the paint of
// a widget that opaque children cover completely, such as a panel whose
// children fill their own backgrounds. A paint for render() or grab() counts
// too, because it sends the same Paint event.
class PaintWatch final : public QObject
{
public:
    PaintWatch(QWidget *widget, std::function<void()> painted, bool subtree = false)
        : QObject(widget), widget(widget), painted(std::move(painted))
    {
        setObjectName(QString::fromLatin1(watchName));
        if (subtree)
            QCoreApplication::instance()->installEventFilter(this);
        else
            widget->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Paint && !seen && covers(object)) {
            seen = true;
            QPointer<PaintWatch> guard(this);
            qt::invoke(
                    this,
                    [guard] {
                        if (guard) {
                            guard->painted();
                            guard->deleteLater();
                        }
                    },
                    Qt::QueuedConnection);
        } else if (event->type() == QEvent::Hide && !seen && object == widget) {
            // Hiding an ancestor sends the widget a Hide too. The app-wide
            // filter goes at once, not with the deferred delete.
            QCoreApplication::instance()->removeEventFilter(this);
            widget->removeEventFilter(this);
            deleteLater();
        }
        return false;
    }

private:
    QWidget *widget;
    std::function<void()> painted;
    bool seen = false;

    bool covers(QObject *object) const
    {
        return object == widget
                || (object->isWidgetType() && widget->isAncestorOf(static_cast<QWidget *>(object)));
    }
};
} // namespace

void afterNextPaint(QWidget *widget, std::function<void()> painted)
{
    new PaintWatch(widget, std::move(painted));
}

void repaintThen(QObject *context, const QVector<QWidget *> &widgets, std::function<void()> call)
{
    QVector<QPointer<QWidget>> shown;
    for (auto *widget : widgets)
        shown.append(widget);
    // Let the click handler return before painting. Queue the call separately
    // so any work Qt posted while painting can run before the call, which can
    // keep the GUI thread busy.
    qt::invoke(
            context,
            [context, shown, call = std::move(call)]() mutable {
                for (const auto &widget : shown)
                    if (widget && widget->isVisible())
                        widget->repaint();
                qt::invoke(context, std::move(call), Qt::QueuedConnection);
            },
            Qt::QueuedConnection);
}

PanelTiming::PanelTiming(const QString &panel) : active(diagnosticsActive())
{
    if (!active)
        return;
    total.start();
    step.start();
    fields["panel"] = panel;
}

void PanelTiming::stage(const char *name)
{
    if (!active)
        return;
    fields[QString::fromLatin1(name) + "_ms"] = step.nsecsElapsed() / 1e6;
    step.restart();
}

void PanelTiming::field(const char *name, double value)
{
    if (active)
        fields[QString::fromLatin1(name)] = value;
}

void PanelTiming::finish(QWidget *widget)
{
    // A hidden panel never paints, so a watch would report a later, unrelated paint.
    if (!active || !widget || !widget->isVisible())
        return;
    stage("open");
    // A newer opening replaces a watch that never saw its paint.
    for (auto *old : widget->findChildren<QObject *>(QString::fromLatin1(watchName),
                                                     Qt::FindDirectChildrenOnly))
        delete old;
    new PaintWatch(
            widget,
            [total = total, step = step, fields = fields]() mutable {
                fields["paint_ms"] = step.nsecsElapsed() / 1e6;
                fields["total_ms"] = total.nsecsElapsed() / 1e6;
                diagnostic("panel-open", fields, false);
            },
            true);
}
} // namespace kobalt::ui
