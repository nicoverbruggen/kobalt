#include "../frame_handoff.h"
#include "../tap_trace.h"
#include "color_refresh.h"
#include "input.h"
#include "strip_sweep.h"
#include <cstring>
#include <memory>
#include <QPainter>
#include <QGuiApplication>
#include <QWindow>
#include <QScreen>
#include <functional>
#include <QtFbSupport/private/qfbbackingstore_p.h>
#include <QtFbSupport/private/qfbscreen_p.h>
#include <QtFbSupport/private/qfbwindow_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>
#include <QtGui/private/qgenericunixfontdatabase_p.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qwindowsysteminterface.h>
#include <qpa/qplatformintegration.h>
#include <inkview.h>
#include "panel_orientation.h"

namespace {
// Trace the raster backing store without changing how Qt posts or coalesces
// screen updates. A flush can also expose an already painted frame.
class BackingStore final : public QFbBackingStore
{
public:
    using QFbBackingStore::QFbBackingStore;

    void beginPaint(const QRegion &region) override
    {
        QFbBackingStore::beginPaint(region);
        pbtrace::mark("backing-paint-begin", ++paintNumber, region.boundingRect());
    }

    void endPaint() override
    {
        QFbBackingStore::endPaint();
        pbtrace::mark("backing-paint-end", paintNumber);
    }

    void flush(QWindow *window, const QRegion &region, const QPoint &offset) override
    {
        pbtrace::mark("backing-flush-begin", paintNumber, region.boundingRect().translated(offset));
        if (window && !region.isEmpty()) {
            const auto painted = window->property(kobalt::pocketbook::handoff::painted);
            if (painted.isValid()
                && painted == window->property(kobalt::pocketbook::handoff::requested)) {
                window->setProperty(kobalt::pocketbook::handoff::flushed, painted);
                window->setProperty(kobalt::pocketbook::handoff::painted, {});
            }
        }
        QFbBackingStore::flush(window, region, offset);
        pbtrace::mark("backing-flush-end", paintNumber);
    }

private:
    int paintNumber = 0;
};

class Screen final : public QFbScreen
{
public:
    bool initialize() override
    {
        qputenv("SUPPORT_EVT_ORIENTATION", "YES");
        OpenScreen();
        pocketbook::restorePanelOrientation();
        SetPanelType(PANEL_DISABLED);
        iv_fullscreen();
        canvas.reset(GetTaskFramebuffer(GetCurrentTask()));
        if (!canvas || !canvas->addr || canvas->width <= 0 || canvas->height <= 0
            || (canvas->depth != 8 && canvas->depth != 24)
            || canvas->scanline < qint64(canvas->width) * (canvas->depth / 8))
            return false;
        color = canvas->depth == 24;
        panel = QImage(canvas->addr, canvas->width, canvas->height, canvas->scanline,
                       color ? QImage::Format_RGB888 : QImage::Format_Grayscale8);
        if (panel.isNull())
            return false;
        mGeometry = panel.rect();
        mFormat = QImage::Format_RGB32;
        mDepth = 32;
        dpi = get_screen_dpi();
        if (dpi <= 0)
            dpi = 300;
        mPhysicalSize = QSizeF(panel.size()) * (25.4 / dpi);
        initializeCompositor();
        // Pace the strips without blocking input. InkView has no per-band submission marker.
        sweepTimer.setInterval(20);
        sweepTimer.setTimerType(Qt::PreciseTimer);
        connect(&sweepTimer, &QTimer::timeout, this, &Screen::submitStrip);
        connect(qGuiApp, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (color && state == Qt::ApplicationActive)
                        firstFrame = true; // The firmware may have displayed color in another task.
                    if (state != Qt::ApplicationActive && sweepTimer.isActive()) {
                        sweepTimer.stop();
                        sweep = {};
                        firstFrame = true;
                    }
                });
        QCoreApplication::instance()->setProperty("kobalt.colorDisplay", color);
        return true;
    }

    std::function<void(QRect, QTransform)> remapInput;

    void launchFrame(const QImage &frame, bool submit)
    {
        if (frame.isNull() || frame.size() != mGeometry.size())
            return;
        sweepTimer.stop();
        sweep = {};
        copyToPanel(frame, mGeometry);
        // A task switch can expose this memory before Qt gets a paint event.
        // Only a cold start owns the display here. Never refresh over Home.
        if (submit) {
            if (color)
                FullUpdateHQ();
            else
                FullUpdate();
            firstFrame = false;
        }
    }

    void repaintPanel()
    {
        sweepTimer.stop();
        sweep = {};
        firstFrame = true;
        setDirty(mGeometry);
    }

    void submitPendingFrame()
    {
        if (mUpdatePending) {
            pbtrace::mark("frame-before-firmware-poll");
            QCoreApplication::sendPostedEvents(this, QEvent::UpdateRequest);
        }
    }

    bool sweeping() const { return sweepTimer.isActive(); }

    void setDirty(const QRect &rect) override
    {
        if (pbtrace::tracing())
            pbtrace::mark("screen-dirty", mUpdatePending, rect);
        QFbScreen::setDirty(rect);
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::UpdateRequest)
            pbtrace::mark("screen-update-delivered");
        return QFbScreen::event(event);
    }

    QRegion doRedraw() override
    {
        pbtrace::mark("redraw-start");
        QRegion damage;
        auto *store = fullscreenBackingStore();
        if (store) {
            // The window already contains the complete frame. Skip the compositor's
            // clear and copy, including when a partial repaint exposes only one row.
            damage = mRepaintRegion.intersected(mGeometry);
            mRepaintRegion = {};
        } else {
            damage = QFbScreen::doRedraw().intersected(mGeometry);
        }
        if (damage.isEmpty()) {
            pbtrace::mark("no-damage");
            return damage;
        }
        bool full = firstFrame;
        int direction = 0;
        QRect body;
        for (auto *window : QGuiApplication::topLevelWindows()) {
            const int turn = window->property("kobalt.pageTurnDirection").toInt();
            const QRect pageBody = window->property("kobalt.pageTurnBody").toRect();
            if (turn || !pageBody.isEmpty()) {
                if (!mWindowStack.isEmpty() && window == mWindowStack.first()->window()
                    && window->isVisible()) {
                    direction = turn;
                    body = toPanel.mapRect(pageBody);
                }
                window->setProperty("kobalt.pageTurnBody", {});
                window->setProperty("kobalt.pageTurnDirection", 0);
            }
            if (window->property("kobalt.fullRefresh").toBool()) {
                full = true;
                window->setProperty("kobalt.fullRefresh", false);
            }
        }
        const QRect logical = damage.boundingRect();
        QRect rect = toPanel.mapRect(logical);
        // Another paint supersedes a partly submitted turn. Include every strip
        // so rapid turns or opening the menu cannot strand old page pixels.
        if (sweepTimer.isActive()) {
            sweepTimer.stop();
            rect = rect.united(sweep.area);
            sweep = {};
            direction = 0;
        }
        const QRect refreshArea = full ? panel.rect() : rect;
        const auto bands = pocketbook::paintForRefresh(
                panel, refreshArea, firstFrame, full ? QRect() : body, toPanel.m11() == 0, [&] {
                    if (store) {
                        store->lock();
                        copyToPanel(store->image(), damage);
                        store->unlock();
                    } else {
                        copyToPanel(mScreenImage, damage);
                    }
                });
        if (pbtrace::tracing()) {
            if (canvas->addr != panel.constBits())
                pbtrace::mark("panel-image-detached");
            // Compare a fixed grid across consecutive frames. Log counts only.
            // A zero count can also mean the changes fell between sample points.
            int changed = 0;
            int index = 0;
            for (int y = 0; y < panel.height(); y += 16) {
                for (int x = 0; x < panel.width(); x += 16, ++index) {
                    const auto pixel = panel.pixel(x, y);
                    if (index >= priorSamples.size())
                        priorSamples.append(pixel);
                    else if (priorSamples[index] != pixel) {
                        ++changed;
                        priorSamples[index] = pixel;
                    }
                }
            }
            pbtrace::mark(store ? "direct-frame" : "composed-frame", changed, rect);
        }
        const bool hq = bands.first().hq;
        if (full) {
            pbtrace::mark("full-submit", damage.rectCount(), refreshArea);
            if (hq)
                FullUpdateHQ();
            else
                FullUpdate();
            firstFrame = false;
        } else if (bands.size() == 1 && !hq && direction && logical.width() >= 128
                   && logical.height() >= 128
                   && QGuiApplication::applicationState() == Qt::ApplicationActive) {
            sweep = pocketbook::StripSweep::across(logical, direction, toPanel);
            sweepTimer.start();
            submitStrip();
        } else {
            for (const auto &band : bands) {
                const auto &area = band.area;
                pbtrace::mark("partial-submit", band.hq, area);
                if (band.hq)
                    PartialUpdateHQ(area.x(), area.y(), area.width(), area.height());
                else
                    PartialUpdate(area.x(), area.y(), area.width(), area.height());
            }
        }
        pbtrace::mark("refresh-return");
        for (auto *fbWindow : mWindowStack) {
            auto *window = fbWindow->window();
            if (!window->isVisible())
                continue;
            const auto ticket = window->property(kobalt::pocketbook::handoff::flushed);
            if (ticket.isValid()
                && ticket == window->property(kobalt::pocketbook::handoff::requested)) {
                pbtrace::mark("chapter-frame-submitted", ticket.toInt());
                window->setProperty(kobalt::pocketbook::handoff::flushed, {});
                window->setProperty(kobalt::pocketbook::handoff::requested, {});
            }
            break;
        }
        return damage;
    }

private:
    void submitStrip()
    {
        const QRect rect = sweep.next();
        if (color)
            PartialUpdate(rect.x(), rect.y(), rect.width(), rect.height());
        else
            DynamicUpdate(rect.x(), rect.y(), rect.width(), rect.height());
        pbtrace::mark("strip-submitted", sweep.direction * sweep.submitted, rect);
        if (sweep.submitted == sweep.count()) {
            sweepTimer.stop();
            sweep = {};
        }
    }

    QTimer sweepTimer;
    pocketbook::StripSweep sweep;

    QFbBackingStore *fullscreenBackingStore() const
    {
        if (mCursor)
            return nullptr;
        for (auto *window : mWindowStack) {
            if (!window->window()->isVisible())
                continue;
            auto *store = window->backingStore();
            if (!store || window->geometry() != mGeometry || window->window()->opacity() != 1
                || !window->window()->mask().isEmpty())
                return nullptr;
            const QImage image = store->image();
            return image.format() == QImage::Format_RGB32 && image.size() == mGeometry.size()
                    ? store
                    : nullptr;
        }
        return nullptr;
    }

    void copyToPanel(const QImage &source, const QRegion &damage)
    {
        QPainter painter(&panel);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.setWorldTransform(toPanel);
        for (const QRect &rect : damage) {
            if (!toPanel.isIdentity() || color || source.format() != QImage::Format_RGB32) {
                painter.drawImage(rect, source, rect);
                continue;
            }

            // Adjacent rows often match in margins, controls and illustrations.
            // Convert each distinct row with Qt and reuse the result for its run.
            const auto rowBytes = size_t(rect.width()) * sizeof(QRgb);
            int first = rect.top();
            for (int y = first + 1; y <= rect.bottom(); ++y) {
                const auto *pixels = source.constScanLine(y) + rect.left() * sizeof(QRgb);
                if (std::memcmp(pixels, pixels - source.bytesPerLine(), rowBytes) != 0)
                    continue;
                if (first < y) {
                    const QRect rows(rect.left(), first, rect.width(), y - first);
                    painter.drawImage(rows, source, rows);
                }
                auto *line = panel.scanLine(y) + rect.left();
                std::memcpy(line, line - panel.bytesPerLine(), rect.width());
                first = y + 1;
            }
            if (first <= rect.bottom()) {
                const QRect rows(rect.left(), first, rect.width(), rect.bottom() - first + 1);
                painter.drawImage(rows, source, rows);
            }
        }
    }

public:
    void rotate(Qt::ScreenOrientation requested)
    {
        if (requested == orientation || requested == Qt::PrimaryOrientation)
            return;
        const int angle = screen()->angleBetween(Qt::PortraitOrientation, requested);
        const QSize logical = angle % 180 ? panel.size().transposed() : panel.size();
        QTransform rotation;
        rotation.rotate(angle);
        const auto extent = rotation.mapRect(QRectF(QPointF(), QSizeF(logical)));
        toPanel = rotation * QTransform::fromTranslate(-extent.left(), -extent.top());
        const QRect bounds(QPoint(), logical);
        if (remapInput)
            remapInput(bounds, toPanel.inverted());
        orientation = requested;
        mPhysicalSize = QSizeF(logical) * (25.4 / dpi);
        setGeometry(bounds);
        QWindowSystemInterface::handleScreenOrientationChange(screen(), requested);
        repaintPanel();
    }

private:
    Qt::ScreenOrientation orientation = Qt::PortraitOrientation;
    QTransform toPanel;
    int dpi = 300;
    // InkView attaches the task's shared memory on each acquisition. Keep the
    // mapping alive until the QImage that borrows its pixels is destroyed.
    std::unique_ptr<icanvas, decltype(&ReleaseTaskFramebuffer)> canvas{ nullptr,
                                                                        ReleaseTaskFramebuffer };
    QImage panel;
    QVector<QRgb> priorSamples;
    bool color = false;
    bool firstFrame = true;
};

class Integration final : public QPlatformIntegration
{
public:
    void initialize() override
    {
        screen = new Screen;
        if (!screen->initialize())
            qFatal("PocketBook: unsupported task framebuffer format or stride");
        QWindowSystemInterface::handleScreenAdded(screen);
        input = std::make_unique<pocketbook::Input>(screen->geometry());
        QObject::connect(input.get(), &pocketbook::Input::launchFrame, screen,
                         &Screen::launchFrame);
        QObject::connect(input.get(), &pocketbook::Input::beforeFirmwarePoll, screen,
                         &Screen::submitPendingFrame);
        QObject::connect(input.get(), &pocketbook::Input::panelCleared, screen,
                         &Screen::repaintPanel);
        input->sweeping = [this] { return screen->sweeping(); };
        screen->remapInput = [this](QRect bounds, QTransform inverse) {
            input->setGeometry(bounds, inverse);
        };
    }

    ~Integration() override
    {
        input.reset();
        if (screen) {
            screen->remapInput = {};
            QWindowSystemInterface::handleScreenRemoved(screen);
            // ClearOnExit closes the display and can terminate the process.
            // Release the task framebuffer first and suppress the exit refresh.
            DisableExitHourglass();
            ClearOnExit();
        }
    }

    QPlatformWindow *createPlatformWindow(QWindow *window) const override
    {
        QObject::connect(window, &QWindow::contentOrientationChanged, screen, &Screen::rotate);
        return new QFbWindow(window);
    }

    QPlatformBackingStore *createPlatformBackingStore(QWindow *window) const override
    {
        return new BackingStore(window);
    }

    QPlatformFontDatabase *fontDatabase() const override { return &fonts; }

    QAbstractEventDispatcher *createEventDispatcher() const override
    {
        return createUnixEventDispatcher();
    }

private:
    std::unique_ptr<pocketbook::Input> input;
    Screen *screen = nullptr;
    mutable QGenericUnixFontDatabase fonts;
};

class Plugin final : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "pocketbook.json")

    QPlatformIntegration *create(const QString &key, const QStringList &) override
    {
        return key.compare(QStringLiteral("pocketbook"), Qt::CaseInsensitive) == 0 ? new Integration
                                                                                   : nullptr;
    }
};
} // namespace

#include "pocketbook.moc"
