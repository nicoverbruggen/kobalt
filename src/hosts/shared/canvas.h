#pragma once
#include <QAbstractButton>
#include <QApplication>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsProxyWidget>
#include <QInputMethod>
#include <QScopedValueRollback>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QMouseEvent>
#include <QPointer>
#include <QTouchEvent>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include <QPointingDevice>
#endif
#include <QResizeEvent>
#include <QPaintEvent>
#include <QtMath>
#include <functional>
#include "ui/input/input.h"
#include "support/qt_compat.h"

namespace kobalt::shell {
// A graphics proxy can leave new children with updates disabled after layout.
// The pending flag belongs to the host. Clear it before resolving the current
// widget, since fitting the canvas can queue another resize during the repair.
template <class CurrentWidget>
void deferChildUpdateRepair(QObject *host, bool &pending, CurrentWidget currentWidget)
{
    if (pending)
        return;
    pending = true;
    qt::later(0, host, [&pending, currentWidget] {
        pending = false;
        QWidget *root = currentWidget();
        if (!root)
            return;
        // Only undo inherited disables whose parent can paint again.
        for (auto *child : root->findChildren<QWidget *>())
            if (!child->updatesEnabled() && !child->testAttribute(Qt::WA_ForceUpdatesDisabled)
                && child->parentWidget() && child->parentWidget()->updatesEnabled())
                child->setUpdatesEnabled(true);
    });
}

// Pass the painter's clip region to QWidget so separate damaged rectangles stay separate.
class RegionProxy final : public QGraphicsProxyWidget
{
public:
    RegionProxy(bool nativePixels, CacheMode mode) : nativePixels(nativePixels)
    {
        setCacheMode(mode);
    }

    void setNativePixels(bool value)
    {
        if (nativePixels == value)
            return;
        nativePixels = value;
        resetRaster();
    }

    void setRasterScale(qreal value)
    {
        value = qBound(.1, value, 2.0);
        if (rasterScale == value)
            return;
        rasterScale = value;
        resetRaster();
    }

    QSize rasterSize() const { return pixels.size(); }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *) override
    {
        if (!widget() || !widget()->isVisible())
            return;
        // The cache clears a pixel-aligned margin outside exposedRect. Repaint
        // its entire clip, or that margin becomes a blank strip on hover.
        const QRegion region =
                (painter->hasClipping() ? painter->clipRegion()
                                        : QRegion(option->exposedRect.toAlignedRect()))
                & QRegion(rect().toAlignedRect());
        if (region.isEmpty())
            return;
        if (!nativePixels) {
            // Keep images smooth while Qt paints rules directly on the target pixel grid.
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            widget()->render(painter, region.boundingRect().topLeft(), region);
            painter->restore();
            return;
        }
        // Keep the source layout fixed while choosing the preview's raster resolution.
        // This buffer is at most 64 MiB and is independent of the proxy cache.
        constexpr qreal maximumPixels = 16 * 1024 * 1024;
        const QSize screen = widget()->size();
        if (screen.isEmpty())
            return;
        const qreal scale =
                qMin(rasterScale, qSqrt(maximumPixels / (qreal(screen.width()) * screen.height())));
        QSize target(qMax(1, qRound(screen.width() * scale)),
                     qMax(1, qRound(screen.height() * scale)));
        if (qreal(target.width()) * target.height() > maximumPixels)
            target.setHeight(qMax(1, int(maximumPixels / target.width())));
        QRegion damage = region;
        if (pixels.size() != target) {
            pixels = QImage(target, QImage::Format_ARGB32_Premultiplied);
            if (pixels.isNull())
                return;
            pixels.fill(Qt::transparent);
            damage = widget()->rect();
        }
        {
            QPainter source(&pixels);
            source.setRenderHint(QPainter::SmoothPixmapTransform);
            source.scale(qreal(target.width()) / screen.width(),
                         qreal(target.height()) / screen.height());
            widget()->render(&source, damage.boundingRect().topLeft(), damage);
        }
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(QRectF(widget()->rect()), pixels, QRectF(pixels.rect()));
        painter->restore();
    }

private:
    void resetRaster()
    {
        pixels = {};
        const auto mode = cacheMode();
        if (mode != NoCache) {
            setCacheMode(NoCache);
            setCacheMode(mode);
        }
        update();
    }

    bool nativePixels;
    qreal rasterScale = 1;
    QImage pixels;
};

// Keep the existing UI in physical pixels. Qt maps its damage rectangles to
// the Android surface. Most controls receive mouse input through the proxy.
// A widget that sets kobalt_native_touch receives mapped touch contacts instead.
class WidgetCanvas : public QGraphicsView
{
public:
    explicit WidgetCanvas(QWidget *parent,
                          QGraphicsItem::CacheMode cache = QGraphicsItem::DeviceCoordinateCache)
        : QGraphicsView(parent), proxyCache(cache)
    {
        viewport()->setAttribute(Qt::WA_AcceptTouchEvents);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        // Use regional updates for separate scene items and popup widgets.
        setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
        setScene(new QGraphicsScene(this));
    }

    void setContent(QWidget *widget, bool nativePixels = false, qreal rasterScale = 1)
    {
        content = widget;
        proxy = new RegionProxy(nativePixels, proxyCache);
        proxy->setRasterScale(rasterScale);
        scene()->addItem(proxy);
        proxy->setWidget(widget);
    }

    void setNativePixels(bool value)
    {
        if (proxy)
            proxy->setNativePixels(value);
    }

    void setRasterScale(qreal value)
    {
        if (proxy)
            proxy->setRasterScale(value);
    }

    QSize rasterSize() const { return proxy ? proxy->rasterSize() : QSize(); }

    QSize pixelSize() const
    {
        const auto dpr = qt::pixelRatio(this);
        return { qRound(viewport()->width() * dpr), qRound(viewport()->height() * dpr) };
    }

    void fitContent()
    {
        const auto pixels = pixelSize();
        if (pixels.isEmpty())
            return;
        if (content)
            content->resize(pixels);
        const auto dpr = qt::pixelRatio(this);
        setTransform(QTransform::fromScale(1.0 / dpr, 1.0 / dpr));
        setSceneRect(QRectF(QPointF(), pixels));
    }

    QPointer<QWidget> content;
    std::function<void()> cancelGesture;

    // Rules of this width in the Mid color along the top and bottom, between
    // the canvas and the system bars. The view's contents sit between them.
    void setEdgeRules(int width)
    {
        if (edgeRules == width)
            return;
        edgeRules = width;
        setViewportMargins(0, width, 0, width);
        update();
    }

    std::function<void()> viewportResized;
    std::function<void(QRegion)> framePreparing;
    std::function<void(QRegion)> framePainted;

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QGraphicsView::resizeEvent(event);
        if (viewportResized)
            viewportResized();
    }

    bool event(QEvent *event) override
    {
        const auto type = event->type();
        const bool handled = QGraphicsView::event(event);
        if (type == QEvent::Paint && edgeRules > 0) {
            QPainter painter(this);
            const auto ink = palette().color(QPalette::Mid);
            painter.fillRect(0, 0, width(), edgeRules, ink);
            painter.fillRect(0, height() - edgeRules, width(), edgeRules, ink);
        }
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
        bool scaleChanged = type == QEvent::ScreenChangeInternal;
#else
        bool scaleChanged = false;
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        scaleChanged = scaleChanged || type == QEvent::DevicePixelRatioChange;
#endif
        if (scaleChanged && viewportResized)
            viewportResized();
        if (scaleChanged || type == QEvent::InputMethodQuery || type == QEvent::FocusIn
            || type == QEvent::Move || type == QEvent::Resize) {
            updateInputGeometry();
        }
        return handled;
    }

    bool viewportEvent(QEvent *event) override
    {
        const auto type = event->type();
        if (type == QEvent::Paint) {
            const auto region = static_cast<QPaintEvent *>(event)->region();
            if (framePreparing)
                framePreparing(region);
            const bool handled = QGraphicsView::viewportEvent(event);
            if (framePainted)
                framePainted(region);
            return handled;
        }
        if (type == QEvent::TouchBegin || type == QEvent::TouchUpdate || type == QEvent::TouchEnd
            || type == QEvent::TouchCancel) {
            if (!isInteractive() && type != QEvent::TouchCancel) {
                event->accept();
                return true;
            }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            const auto *touch = static_cast<QTouchEvent *>(event);
            // Trackpads already send pointer events. Their finger positions
            // are not screen coordinates and must not become a second mouse gesture.
            if (touch->pointingDevice()
                && touch->pointingDevice()->type() == QInputDevice::DeviceType::TouchPad) {
                event->accept();
                return true;
            }
#endif
        }
        if (type == QEvent::TouchCancel) {
            cancel();
            event->accept();
            return true;
        }
        if (type != QEvent::TouchBegin && type != QEvent::TouchUpdate && type != QEvent::TouchEnd)
            return QGraphicsView::viewportEvent(event);
        const auto *touch = static_cast<QTouchEvent *>(event);
        // Qt 5.2 and Qt 6 name touch points differently; the helper reads both.
        const auto points = ui::touchContacts(touch);
        if (content && type == QEvent::TouchBegin && !points.isEmpty()) {
            const auto position = mapToScene(points.first().position.toPoint()).toPoint();
            target = content->childAt(position);
            if (!target)
                target = content;
            nativeTouch = target->property("kobalt_native_touch").toBool();
        }
        if (nativeTouch && target && content) {
            QVector<ui::TouchContact> contacts;
            for (const auto &point : points) {
                const auto scene = mapToScene(point.position.toPoint()).toPoint();
                contacts.append({ point.id, target->mapFrom(content, scene), point.released });
            }
            ui::MappedTouchEvent mapped(*touch, std::move(contacts));
            QApplication::sendEvent(target, &mapped);
            if (type == QEvent::TouchEnd) {
                target.clear();
                nativeTouch = false;
            }
            event->accept();
            return true;
        }
        if (!content || points.size() != 1) {
            cancel();
            event->accept();
            return true;
        }
        const auto position = mapToScene(points.first().position.toPoint()).toPoint();
        if (type == QEvent::TouchBegin) {
            target = content->childAt(position);
            if (!target)
                target = content;
            focusTextField();
        }
        if (target) {
            const bool release = type == QEvent::TouchEnd;
            const auto mouseType = type == QEvent::TouchBegin ? QEvent::MouseButtonPress
                    : release                                 ? QEvent::MouseButtonRelease
                                                              : QEvent::MouseMove;
            const QPoint local = target->mapFrom(content, position);
            QMouseEvent mouse(mouseType, local, target->mapToGlobal(local),
                              type == QEvent::TouchUpdate ? Qt::NoButton : Qt::LeftButton,
                              release ? Qt::NoButton : Qt::LeftButton, touch->modifiers());
            mouse.setTimestamp(touch->timestamp());
            QApplication::sendEvent(target, &mouse);
            if (release)
                target.clear();
        }
        event->accept();
        return true;
    }

private:
    const QGraphicsItem::CacheMode proxyCache;
    int edgeRules = 0;
    QPointer<RegionProxy> proxy;
    QPointer<QWidget> target;
    bool nativeTouch = false;
    bool updatingInputGeometry = false;

    // Qt gives click focus only for a spontaneous press, and the canvas sends its
    // own. Without this, a tapped text field opens the system keyboard but does
    // not receive its text.
    void focusTextField()
    {
        for (QWidget *widget = target; widget && widget != content;
             widget = widget->parentWidget()) {
            if (widget->isEnabled() && widget->testAttribute(Qt::WA_InputMethodEnabled)
                && (widget->focusPolicy() & Qt::ClickFocus)) {
                widget->setFocus(Qt::MouseFocusReason);
                return;
            }
        }
    }

    void updateInputGeometry()
    {
#if QT_VERSION < QT_VERSION_CHECK(5, 7, 0)
        // Qt 5.2 has no input item clip rectangle. Kobo's keyboard is Kobalt's own.
        return;
#else
        auto *focus = QGuiApplication::focusObject();
        if (updatingInputGeometry || (focus != this && focus != viewport()) || !proxy
            || !proxy->hasFocus() || !QGraphicsView::inputMethodQuery(Qt::ImEnabled).toBool()) {
            return;
        }
        auto *editor = proxy && proxy->widget() ? proxy->widget()->focusWidget() : nullptr;
        if (!editor) {
            return;
        }
        const auto clip = editor->inputMethodQuery(Qt::ImInputItemClipRectangle);
        if (!clip.isValid() || clip.toRectF().isEmpty()) {
            return;
        }
        const QRectF item = clip.toRectF().translated(proxy->subWidgetRect(editor).topLeft());
        const QRectF rectangle = viewportTransform().mapRect(proxy->mapRectToScene(item));
        QScopedValueRollback<bool> updating(updatingInputGeometry, true);
        // Qt's QWidget focus and resize events cache either the unscaled child
        // rectangle or the whole view. Map the editor's clip without rounding
        // through QRect, which can add a physical pixel at fractional scales.
        auto *input = QGuiApplication::inputMethod();
        input->setInputItemRectangle(rectangle);
        const QPoint offset = viewport()->mapTo(window(), QPoint());
        input->setInputItemTransform(QTransform::fromTranslate(offset.x(), offset.y()));
#endif
    }

    void cancel()
    {
        // Cancellation handlers can delete the target or start another gesture.
        QPointer<QWidget> cancelled = target;
        target.clear();
        nativeTouch = false;
        if (cancelled) {
            QTouchEvent event(QEvent::TouchCancel);
            QApplication::sendEvent(cancelled, &event);
        }
        if (auto *button = qobject_cast<QAbstractButton *>(cancelled.data()))
            button->setDown(false);
        if (content && cancelGesture)
            cancelGesture();
    }
};

} // namespace kobalt::shell
