#include "refresh_simulation.h"
#include "app/reader/views/reading_page.h"
#include "hosts/standalone/canvas.h"
#include "hosts/standalone/reader.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "render/image_damage.h"
#include <QComboBox>
#include <QGraphicsColorizeEffect>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QStackedWidget>
#include <utility>

namespace kobalt::platform {
static QPointer<QWidget> readerWindow;

void setReaderRefreshWindow(QWidget *widget)
{
    readerWindow = widget;
}

QWidget *readerRefreshWindow()
{
    return readerWindow.data();
}
} // namespace kobalt::platform

namespace kobalt::desktop {
RefreshSimulation::RefreshSimulation(QObject *window, standalone::ReaderController &controller,
                                     standalone::WidgetCanvas *canvas, QComboBox *picker,
                                     std::function<bool()> canPresent)
    : controller(controller),
      canvas(canvas),
      refreshPreviewPicker(picker),
      canPresent(std::move(canPresent))
{
    refreshFlash = new QLabel(canvas->viewport());
    refreshFlash->setObjectName("desktopRefreshFlash");
    refreshFlash->setAttribute(Qt::WA_TransparentForMouseEvents);
    refreshFlash->setScaledContents(true);
    refreshFlash->hide();
    captureRefreshTimer.setSingleShot(true);
    connect(&captureRefreshTimer, &QTimer::timeout, this, &RefreshSimulation::capture);
    refreshTransition.setObjectName("desktopEinkTransition");
    refreshTransition.setParent(window);
    refreshTransition.setStartValue(0.0);
    refreshTransition.setEndValue(1.0);
    connect(&refreshTransition, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &progress) { showRefreshStep(progress.toReal()); });
    connect(&refreshTransition, &QVariantAnimation::finished, this, [this] {
        activeRefresh = {};
        refreshSource = refreshTarget = {};
        startRefresh();
    });
}

void RefreshSimulation::changeProfile(QStackedWidget *stack,
                                      const std::function<void()> &applyLibraryTheme)
{
    clear();
    const int profile = refreshPreviewPicker->currentData().toInt();
    auto *grayscale = qobject_cast<QGraphicsColorizeEffect *>(stack->graphicsEffect());
    if (profile == Carta1300 && !grayscale) {
        grayscale = new QGraphicsColorizeEffect(stack);
        grayscale->setColor(Qt::black);
        stack->setGraphicsEffect(grayscale);
    }
    if (grayscale)
        grayscale->setEnabled(profile == Carta1300);
    if (auto *reader = controller.window()) {
        platform::takeReaderRefresh(reader);
        reader->refreshHostPresentation();
    } else {
        applyLibraryTheme();
    }
    if (profile == NoSimulation)
        canvas->framePainted = {};
    else
        canvas->framePainted = [guard = QPointer<RefreshSimulation>(this)](const QRegion &damage) {
            if (guard)
                guard->previewRefresh(damage);
        };
    capture();
}

void RefreshSimulation::readerOpened()
{
    clear();
    auto *reader = controller.window();
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    if (page) {
        page->previewDirectDamage = [guard = QPointer<RefreshSimulation>(this)](QRegion damage) {
            if (guard && guard->refreshPreviewPicker->currentData().toInt() != NoSimulation)
                guard->pendingDirectRefresh += damage;
        };
    }
}

bool RefreshSimulation::refreshPreviewActive() const
{
    return refreshPreviewPicker->currentData().toInt() != NoSimulation && controller.window()
            && canPresent();
}

void RefreshSimulation::clear()
{
    captureRefreshTimer.stop();
    refreshTransition.stop();
    refreshFlash->hide();
    refreshFlash->clear();
    displayedFrame = renderedFrame = refreshSource = refreshTarget = {};
    submittedRefresh = waitingRefresh = activeRefresh = {};
    pendingDirectRefresh = dragRefreshArea = {};
    if (auto *reader = controller.window()) {
        if (auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage")))
            page->cancelSweepInput();
    }
}

void RefreshSimulation::previewRefresh(const QRegion &damage)
{
    if (!refreshPreviewActive() || capturingRefresh || damage.isEmpty())
        return;
    auto *reader = controller.window();
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    if (!page)
        return;
    const auto refresh = platform::takeReaderRefresh(reader);
    const auto mapRegion = [this](const QRegion &rects) {
        QRegion mapped;
        for (const auto &rect : rects)
            mapped += canvas->viewportTransform().mapRect(QRectF(rect)).toAlignedRect();
        return mapped;
    };
    const auto direct = mapRegion(std::exchange(pendingDirectRefresh, {}));
    const bool dragging = reader->property("reader_annotation_drag").toBool();
    Waveform waveform = page->takePreviewSweepFrame() ? Waveform::Immediate : Waveform::Ui;
    QRegion region;
    if (refresh.clean) {
        waveform = Waveform::Cleanup;
        region = canvas->viewport()->rect();
        if (!dragging)
            dragRefreshArea = {};
    } else if (refresh.pageTurn && !page->sweeping()) {
        const bool dark = reader->property("reader_dark").toBool();
        const bool color = refreshPreviewPicker->currentData().toInt() != Carta1300;
        const bool full =
                platform::pageRefreshContent(reader).needsFullUpdate(reader->rect(), color);
        waveform = Waveform::Text;
        if (refresh.strongPageTurn && !dark && !full) {
            waveform = Waveform::Strong;
            const auto changed = page->pendingStrongPageTurnDamage();
            page->consumeStrongPageTurnDamage(changed);
            region = mapRegion(changed.translated(page->mapTo(reader, QPoint())));
        }
    } else if (dragging && !direct.isEmpty()) {
        waveform = Waveform::Direct;
        region = direct;
        dragRefreshArea += direct;
    } else if (!dragging && !dragRefreshArea.isEmpty()) {
        waveform = Waveform::Text;
        region = std::exchange(dragRefreshArea, {});
    }
    if (waveform > submittedRefresh.waveform)
        submittedRefresh = { waveform, region, {} };
    else if (waveform == submittedRefresh.waveform)
        submittedRefresh.region += region;
    if (!captureRefreshTimer.isActive())
        captureRefreshTimer.start(0);
}

void RefreshSimulation::capture()
{
    if (!refreshPreviewActive())
        return;
    auto *viewport = canvas->viewport();
    const qreal dpr = viewport->devicePixelRatioF();
    QImage frame((QSizeF(viewport->size()) * dpr).toSize(), QImage::Format_RGB32);
    if (frame.isNull())
        return;
    frame.setDevicePixelRatio(dpr);
    frame.fill(Qt::white);
    {
        QScopedValueRollback<bool> capturing(capturingRefresh, true);
        // The retained screen is a viewport child. Leave it out of the capture.
        viewport->render(&frame, QPoint(), {}, QWidget::DrawWindowBackground);
    }
    auto update = std::exchange(submittedRefresh, {});
    if (frame.size() != renderedFrame.size() || dpr != renderedFrame.devicePixelRatio()) {
        clear();
        renderedFrame = displayedFrame = frame;
        refreshFlash->setGeometry(viewport->rect());
        refreshFlash->setPixmap(QPixmap::fromImage(displayedFrame));
        refreshFlash->raise();
        refreshFlash->show();
        return;
    }
    const auto changed = render::imageDamage(renderedFrame, frame);
    if (!changed.isEmpty()) {
        update.damage = QRectF(changed.x() / dpr, changed.y() / dpr, changed.width() / dpr,
                               changed.height() / dpr)
                                .toAlignedRect();
        renderedFrame = std::move(frame);
    }
    update.region &= viewport->rect();
    if (update.waveform == Waveform::Immediate || update.waveform == Waveform::Ui)
        update.damage -= dragRefreshArea;
    update.damage += update.region;
    if (update.damage.isEmpty())
        return;
    if (update.waveform == Waveform::Ui && activeRefresh.waveform == Waveform::Ui
        && waitingRefresh.damage.isEmpty()) {
        // Sample the latest state of a control that changes again before it is displayed.
        refreshTarget = renderedFrame;
        activeRefresh.damage += update.damage;
        return;
    }
    if (update.waveform > waitingRefresh.waveform) {
        waitingRefresh.waveform = update.waveform;
        waitingRefresh.region = update.region;
    } else if (update.waveform == waitingRefresh.waveform) {
        waitingRefresh.region += update.region;
    }
    waitingRefresh.damage += update.damage;
    if (refreshTransition.state() == QAbstractAnimation::Stopped)
        startRefresh();
}

void RefreshSimulation::startRefresh()
{
    if (waitingRefresh.damage.isEmpty())
        return;
    activeRefresh = std::exchange(waitingRefresh, {});
    if (activeRefresh.waveform == Waveform::Immediate) {
        presentRefresh(renderedFrame, activeRefresh.damage);
        activeRefresh = {};
        return;
    }
    refreshSource = displayedFrame;
    refreshTarget = renderedFrame;
    refreshStep = 0;
    const bool carta = refreshPreviewPicker->currentData().toInt() == Carta1300;
    int duration = carta ? 260 : 350;
    switch (activeRefresh.waveform) {
    case Waveform::Ui:
        duration = carta ? 180 : 240;
        break;
    case Waveform::Direct:
        duration = carta ? 140 : 200;
        break;
    case Waveform::Strong:
        duration = carta ? 240 : 300;
        break;
    case Waveform::Cleanup:
        duration = carta ? 600 : 750;
        break;
    case Waveform::Immediate:
    case Waveform::Text:
        break;
    }
    refreshTransition.setCurrentTime(0);
    refreshTransition.setDuration(duration);
    refreshTransition.start();
}

void RefreshSimulation::showRefreshStep(qreal progress)
{
    const auto waveform = activeRefresh.waveform;
    if (waveform == Waveform::Immediate)
        return;
    const bool cleanup = waveform == Waveform::Cleanup;
    const bool inverting = cleanup || waveform == Waveform::Strong;
    // Let the new frame settle after a brief paper flash.
    constexpr qreal paperStart = 0.55;
    constexpr int paperFlashMilliseconds = 40;
    const qreal paperEnd =
            paperStart + qreal(paperFlashMilliseconds) / refreshTransition.duration();
    const int step = progress >= 1.0 || (cleanup && progress >= paperEnd) ? 3
            : cleanup && progress >= paperStart                           ? 2
            : inverting && progress >= 0.20                               ? 1
                                                                          : 0;
    if (step == refreshStep)
        return;
    refreshStep = step;
    if (step == 0)
        return;
    if (step == 1) {
        auto inverted = refreshSource;
        inverted.invertPixels();
        presentRefresh(inverted, activeRefresh.region);
    } else if (step == 2) {
        auto paper = refreshSource;
        paper.fill(controller.window()->property("reader_dark").toBool() ? Qt::black : Qt::white);
        presentRefresh(paper, activeRefresh.region);
    } else if (waveform == Waveform::Direct) {
        auto threshold = refreshTarget;
        const qreal dpr = threshold.devicePixelRatio();
        for (const auto &rect : activeRefresh.region) {
            const auto pixels =
                    QRectF(rect.x() * dpr, rect.y() * dpr, rect.width() * dpr, rect.height() * dpr)
                            .toAlignedRect()
                    & threshold.rect();
            for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
                auto *row = reinterpret_cast<QRgb *>(threshold.scanLine(y));
                for (int x = pixels.left(); x <= pixels.right(); ++x)
                    row[x] = qGray(row[x]) < 128 ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
            }
        }
        presentRefresh(threshold, activeRefresh.damage);
    } else {
        presentRefresh(refreshTarget, activeRefresh.damage);
    }
}

void RefreshSimulation::presentRefresh(const QImage &image, const QRegion &region)
{
    {
        QPainter painter(&displayedFrame);
        painter.setClipRegion(region);
        painter.drawImage(QPoint(), image);
    }
    refreshFlash->setPixmap(QPixmap::fromImage(displayedFrame));
}
} // namespace kobalt::desktop
