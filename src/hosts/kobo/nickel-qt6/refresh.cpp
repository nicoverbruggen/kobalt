#include "display_format.h"
#include "platform/api/keyboard_state.h"
#include "ui/style/widget_theme.h"
#include "platform/api/reader_root.h"
#include "support/diagnostics.h"
#include "../display/annotation_damage.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "refresh.h"
#include "hosts/kobo/display/single_update.h"
#include "engine/blaze/adapter/engine_document.h"
#include "hosts/kobo/display/page_animation.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "hosts/kobo/display/panel_damage.h"
#include "hosts/kobo/display/navigation_refresh.h"
#include "hosts/kobo/display/page_animation_hook.h"
#include "hosts/kobo/display/page_transition.h"
#include "hosts/kobo/display/refresh_policy.h"
#include "hosts/kobo/display/reader_screen.h"
#include "hosts/kobo/display/sleep_refresh.h"
#include <QPushButton>
#include <QVariant>
#include <QPointer>
#include <QPointerEvent>
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QStackedLayout>
#include <QThread>
#include <QScopedValueRollback>
#include <QBackingStore>
#include <QImage>
#include <QWindow>
#include <algorithm>
#include <functional>
#include <utility>

namespace kobalt::platform {
LookupRefreshFlags nativeRefreshFlags = nullptr;
Flush nativeFlush = nullptr;

namespace {
QPointer<QWidget> readerWindow, pageWidget;
bool previousDark = false;
// The area that a selection drag drew with the direct waveform.
QRegion dragArea;
KeyboardRefreshCache keyboardPixels;
AnnotationRepair annotationRepair;
// An MTK lookup inside a backing-store flush belongs to this window.
QWindow *flushingWindow = nullptr;
QPointer<QWidget> paintedImage, pendingSleepFrame, sleepFrame;
QRect flushingImage;

QRect takePaintedImage(QWindow *window)
{
    if (!paintedImage || !window || paintedImage->window()->windowHandle() != window)
        return {};
    auto *widget = paintedImage.data();
    paintedImage.clear();
    if (!widget->isVisible())
        return {};
    return QRect(widget->mapTo(widget->window(), QPoint()), widget->size());
}

constexpr quint64 bit(Qt::WidgetAttribute attribute)
{
    return quint64(1) << (attribute - Qt::WA_KoboEpdFlagsStart);
}

constexpr auto orderedDither = bit(Qt::WA_KoboEpdFlagUseDitheringOrdered);

quint64 ordinaryPolicy(bool dark)
{
    const auto mode = refreshBackend(readerWindow) == RefreshBackend::Imx
            ? Qt::WA_KoboEpdUpdateModePartial
            : refreshBackend(readerWindow) == RefreshBackend::Mtk
            ? Qt::WA_KoboEpdUpdateModeFull
            : Qt::WA_KoboEpdUpdateModeHeuristic;
    return bit(Qt::WA_KoboEpdWfModeAutoText) | bit(mode)
            | (dark ? bit(Qt::WA_KoboEpdFlagDarkMode) : 0);
}

quint64 repairPolicy(bool dark)
{
    return bit(Qt::WA_KoboEpdWfModeAutoImage) | bit(Qt::WA_KoboEpdUpdateModeFull)
            | (dark ? bit(Qt::WA_KoboEpdFlagDarkMode) : 0);
}

// Firmware 6 stores window pixels as RGBA bytes. Painting an RGB32 page into
// that converts every pixel on the GUI thread, which costs several
// milliseconds per page turn. Every Nickel window passes this hook, so the
// first flush tells the engine which format it should draw before any book opens.
void choosePageFormat(QBackingStore *store)
{
    static bool chosen = false;
    auto *device = store->paintDevice();
    if (chosen || !device || device->devType() != QInternal::Image)
        return;
    chosen = true;
    const auto format = static_cast<QImage *>(device)->format();
    if (format == QImage::Format_RGBA8888 || format == QImage::Format_RGBX8888
        || format == QImage::Format_RGBA8888_Premultiplied)
        EngineDocument::setPageFormat(QImage::Format_RGBX8888);
}

// Only a complete, light logo frame is suitable for the direct waveform.
// Keep Cancel interactions and the page underneath on their normal policies.
static bool directOpeningLogo(QWindow *window, const QRegion &damage)
{
    if (!window || damage.rectCount() != 1
        || damage.boundingRect() != QRect(QPoint(), window->size()))
        return false;
    auto *dialog = QApplication::activeModalWidget();
    if (!dialog || dialog->windowHandle() != window
        || !dialog->property("kobalt_opening_logo").toBool()
        || dialog->property("kobalt_revealing_reader").isValid() || QApplication::mouseButtons())
        return false;
    return refreshBackend(dialog->parentWidget()) == RefreshBackend::Mtk;
}

bool readerOwnsScreen()
{
    return qApp && QThread::currentThread() == qApp->thread()
            && platform::readerOwnsScreen(readerWindow);
}

// Home uses the same policy for pressing and releasing a book. My Books
// drops ScreenFlush when it clears the highlight. On MTK let the next
// screen replace that highlight in one update.
constexpr auto ordinary = bit(Qt::WA_KoboEpdFlagCanCollide);
constexpr auto pressFlags = ordinary | bit(Qt::WA_KoboEpdScreenFlush);
constexpr auto homePolicy =
        pressFlags | bit(Qt::WA_KoboEpdWfModeDirect) | bit(Qt::WA_KoboEpdWfModeAutoImage);

// A touch on Home need not generate a mouse press. Only the first flush
// under this finger can use the fast black outline.
class HomePress final : public QObject
{
public:
    explicit HomePress(QObject *parent) : QObject(parent) { parent->installEventFilter(this); }

    bool eventFilter(QObject *, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::MouseButtonPress: {
            const auto *press = dynamic_cast<const QPointerEvent *>(event);
            if (!press || press->pointCount() != 1) {
                age.invalidate();
                return false;
            }
            position = press->points().first().globalPosition().toPoint();
            age.start();
            break;
        }
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
        case QEvent::TouchUpdate:
        case QEvent::MouseButtonRelease:
        case QEvent::KeyPress:
            age.invalidate();
            break;
        default:
            break;
        }
        return false;
    }

    bool take(const QRect &tile)
    {
        const bool match = age.isValid() && !age.hasExpired(250) && tile.contains(position);
        age.invalidate();
        return match;
    }

private:
    QPoint position;
    QElapsedTimer age;
};

QPointer<HomePress> homePress;

struct TilePress
{
    QPointer<QWindow> window;
    QRect area;
    QElapsedTimer painted;
    QPointer<QDialog> opening;
    QPointer<QWidget> item;
    QPointer<QWidget> grid;
    QPointer<QStackedLayout> stack;
    bool home = false;
    bool deferred = false;
};

TilePress tile;

QWidget *bookTile(QWidget *parent, const QRect &area, bool home)
{
    for (auto *item = parent->childAt(area.center()); item && item != parent;
         item = item->parentWidget()) {
        if ((home ? item->inherits("SingleBookHomeWidget")
                  : item->objectName() == QLatin1String("GridViewItemWidget"))
            && QRect(item->mapTo(parent, QPoint()), item->size()) == area)
            return item;
    }
    return nullptr;
}

enum class TileUpdate { Native, Outline, Defer };

TileUpdate tileUpdate(QWindow *window, const QRegion &region, const FlushFlags &flags)
{
    if (tile.deferred)
        return TileUpdate::Native;
    const auto area = region.boundingRect();
    const bool single = window && !readerWindow && region.rectCount() == 1 && flags.size() == 1
            && flags.first().first == area;
    if (tile.opening) {
        auto *parent = tile.opening->parentWidget();
        const auto release = tile.home ? homePolicy : ordinary;
        if (single && flags.first().second == release && window == tile.window && area == tile.area
            && !tile.opening->isVisible() && parent && parent == QApplication::activeWindow()
            && parent->windowHandle() == window && tile.item
            && bookTile(parent, area, tile.home) == tile.item) {
            tile.deferred = true;
            return TileUpdate::Defer;
        }
    } else if (single
               && (flags.first().second == pressFlags || flags.first().second == homePolicy)) {
        tile.home = flags.first().second == homePolicy;
        tile.window = window;
        tile.area = area;
        tile.painted.start();
        if (!tile.home)
            return TileUpdate::Native;
        auto *parent = QApplication::activeWindow();
        tile.item =
                parent && parent->windowHandle() == window ? bookTile(parent, area, true) : nullptr;
        // On a colour panel AutoImage wins over Direct and refreshes the
        // cover just to draw its black outline. Only change the press.
        // A release outside Kobalt keeps Nickel's original image policy.
        if (tile.item && homePress
            && homePress->take(area.translated(window->mapToGlobal(QPoint())))
            && refreshBackend(parent) == RefreshBackend::Mtk)
            return TileUpdate::Outline;
        return TileUpdate::Native;
    }
    if (tile.window)
        tile = {};
    return TileUpdate::Native;
}
} // namespace

void setHomePressEnabled(bool enabled)
{
    if (!enabled || animationPanel(qgetenv("PRODUCT"), "hwtcon") != AnimationPanel::Color)
        delete homePress.data();
    else if (!homePress)
        homePress = new HomePress(qApp);
}

void beginOpeningFeedback(QDialog *loading, const QElapsedTimer &press)
{
    auto *parent = loading ? loading->parentWidget() : nullptr;
    if (parent && tile.window && parent->windowHandle() == tile.window && press.isValid()
        && tile.painted.isValid() && !(tile.painted < press)
        && refreshBackend(parent) == RefreshBackend::Mtk) {
        if (auto *item = bookTile(parent, tile.area, tile.home);
            item && (!tile.home || tile.item == item)) {
            tile.opening = loading;
            tile.item = item;
            return;
        }
    }
    tile = {};
}

// Firmware 6 shows the stack before switching to the new page. Without an
// explicit hide, My Books runs its show handler just to hide again.
// StackOne shows the old page normally when Nickel pops the reader.
void readerPageAppearing()
{
    if (tile.home || !tile.opening || !tile.deferred || !tile.window || !tile.item)
        return;
    auto *grid = tile.item.data();
    while (grid && !grid->isWindow() && !grid->inherits("GridLibraryView"))
        grid = grid->parentWidget();
    if (!grid || grid->isWindow() || grid->window()->windowHandle() != tile.window)
        return;
    auto *parent = grid->parentWidget();
    auto *stack = parent ? qobject_cast<QStackedLayout *>(parent->layout()) : nullptr;
    if (stack && stack->stackingMode() == QStackedLayout::StackOne && stack->currentWidget() == grid
        && !parent->isVisible() && !grid->isVisible() && !grid->isHidden()) {
        tile.grid = grid;
        tile.stack = stack;
        grid->hide();
    }
}

void endOpeningFeedback(bool presented)
{
    const auto previous = std::exchange(tile, TilePress{});
    // A refused push can leave My Books current.
    if (previous.grid && previous.stack && previous.stack->currentWidget() == previous.grid)
        previous.grid->show();
    if (!presented && previous.deferred && previous.opening) {
        auto *parent = previous.opening->parentWidget();
        if (parent && previous.window && parent->windowHandle() == previous.window)
            parent->update(previous.area);
    }
}

bool ownsDisplayUpdate()
{
    if (!qApp || QThread::currentThread() != qApp->thread())
        return false;
    if (platform::readerOwnsScreen(readerWindow))
        return true;
    // A child dialog has its own refresh policy but still draws Kobalt pixels.
    if (readerWindow && readerWindow->isWindow() && readerWindow->isVisible()
        && detail::partOf(readerWindow, QApplication::activeModalWidget()))
        return true;
    return SleepRefresh::matchesFrame(sleepFrame, nullptr, {}, readerWindow);
}

QWidget *readerRefreshWindow()
{
    return readerWindow;
}

void setReaderRefreshWindow(QWidget *widget)
{
    if (widget)
        installPageAnimationHook();
    cancelPageAnimation();
    keyboardPixels.clear();
    annotationRepair = {};
    readerWindow = widget;
    setDisplayFormatWindow(widget);
    previousDark = false;
    dragArea = QRegion();
}

void flushReader(QBackingStore *store, const QRegion &region, QWindow *target, const QPoint &offset,
                 const FlushFlags &flags)
{
    cancelPageAnimation();
    if (qApp && QThread::currentThread() == qApp->thread() && readerWindow
        && ((handoffRefresh(readerWindow).preparingHandoff
             && store->window() != readerHandle(readerWindow))
            || (handoffRefresh(readerWindow).preparingWake
                && store->window() == readerHandle(readerWindow)))
        && (!target || target == store->window()) && offset.isNull())
        return;
    if (!qApp || QThread::currentThread() != qApp->thread()) {
        nativeFlush(store, region, target, offset, flags);
        return;
    }
    auto *window = store->window();
    const QScopedValueRollback<QWindow *> submission(flushingWindow, target ? target : window);
    const QRect image =
            offset.isNull() && (!target || target == window) ? takePaintedImage(window) : QRect();
    const QScopedValueRollback<QRect> painting(flushingImage, image);
    // Apply this after MTK has merged the policies, including any cleanup.
    auto deliver = [&](const QRegion &damage, const FlushFlags &chosen) {
        if (image.isEmpty() || !damage.intersects(image)) {
            nativeFlush(store, damage, target, offset, chosen);
            return;
        }
        FlushFlags shaded = chosen;
        if (shaded.isEmpty())
            for (const auto &part : damage)
                shaded.append({ part, 0 });
        for (auto &entry : shaded)
            if (entry.first.intersects(image))
                entry.second |= orderedDither;
        nativeFlush(store, damage, target, offset, shaded);
    };
    if (window && nickelsFlush(readerWindow, window) && (!target || target == window)
        && offset.isNull() && !region.isEmpty()
        && SleepRefresh::submit(window,
                                readerWindow && handoffRefresh(readerWindow).sleepHandoff
                                        ? readerWindow.data()
                                        : nullptr,
                                nativeRefreshFlags != nullptr)) {
        const QRect screen(QPoint(), window->size());
        const quint64 clean = bit(Qt::WA_KoboEpdWfModeGC16) | bit(Qt::WA_KoboEpdUpdateModeFull);
        tile = {};
        keyboardPixels.clear();
        deliver(QRegion(screen), { { screen, clean } });
        return;
    }
    verifyDisplayFormat(store);
    choosePageFormat(store);
    auto *tileWindow =
            image.isEmpty() && (!target || target == window) && offset.isNull() ? window : nullptr;
    switch (tileUpdate(tileWindow, region, flags)) {
    case TileUpdate::Defer:
        return;
    case TileUpdate::Outline:
        deliver(region,
                { { tile.area,
                    pressFlags | bit(Qt::WA_KoboEpdWfModeDirect)
                            | bit(Qt::WA_KoboEpdUpdateModePartial) } });
        return;
    case TileUpdate::Native:
        break;
    }
    if (directOpeningLogo(tileWindow, region)) {
        const auto policy = bit(Qt::WA_KoboEpdWfModeDirect) | bit(Qt::WA_KoboEpdUpdateModePartial);
        deliver(region, { { region.boundingRect(), policy } });
        return;
    }
    if (!readerOwnsScreen() || store->window() != readerHandle(readerWindow)
        || (target && target != store->window()) || !offset.isNull() || region.isEmpty()
        || !readerWindow->rect().contains(region.boundingRect())) {
        keyboardPixels.clear();
        if (readerWindow)
            cancelRefreshAnimation(readerWindow);
        deliver(region, flags);
        return;
    }
    const auto refresh = takeReaderRefresh(readerWindow);
    const bool dark = ui::WidgetTheme::locallyDark(readerWindow);
    // On MTK, every update of one reader paint is collected and sent as one
    // screen update when the flush ends; see singleUpdate.
    QList<QPair<QRegion, FlushFlags>> batch;
    const auto backend = refreshBackend(readerWindow);
    const bool batching = backend == RefreshBackend::Mtk;
    const bool strongTurn = refresh.strongPageTurn && !refresh.clean && nextAnimationIoctl
            && backend != RefreshBackend::Unknown;
    auto submit = [&](const QRegion &damage, const FlushFlags &chosen) {
        if (batching)
            batch.append({ damage, chosen });
        else
            deliver(damage, chosen);
    };

    struct SendAtEnd
    {
        std::function<void()> send;

        ~SendAtEnd() { send(); }
    } sendAtEnd{ [&] {
        if (batch.isEmpty())
            return;
        UpdateBits bits;
        bits.waveforms = bit(Qt::WA_KoboEpdWfModeAutoText) | bit(Qt::WA_KoboEpdWfModeAutoImage)
                | bit(Qt::WA_KoboEpdWfModeGL16) | bit(Qt::WA_KoboEpdWfModeGLK16)
                | bit(Qt::WA_KoboEpdWfModeGC16) | bit(Qt::WA_KoboEpdWfModeGCK16);
        bits.cleanups = bit(Qt::WA_KoboEpdWfModeAutoImage) | bit(Qt::WA_KoboEpdWfModeGC16)
                | bit(Qt::WA_KoboEpdWfModeGCK16);
        bits.modes = bit(Qt::WA_KoboEpdUpdateModeHeuristic) | bit(Qt::WA_KoboEpdUpdateModeFull)
                | bit(Qt::WA_KoboEpdUpdateModePartial);
        bits.full = bit(Qt::WA_KoboEpdUpdateModeFull);
        bits.partial = bit(Qt::WA_KoboEpdUpdateModePartial);
        bits.text = bit(Qt::WA_KoboEpdWfModeAutoText);
        bits.kept = bit(Qt::WA_KoboEpdFlagDarkMode) | bit(Qt::WA_KoboEpdScreenFlush);
        for (const auto &call : singleUpdate(batch, bits))
            deliver(call.first, call.second);
    } };

    const int direction = refresh.animationDirection;
    const QRect &progressUpdate = refresh.progressDamage;
    const bool pageTurn = refresh.pageTurn;
    const auto transitions = takeControlTransitions(readerWindow);
    if (refresh.clean || (dark && !previousDark)) {
        keyboardPixels.clear();
        // Clear the entire panel, including UI remnants. Entering dark mode
        // always does this.
        previousDark = dark;
        clearAnnotationRepairs(readerWindow);
        const QRect screen = readerWindow->rect();
        // A direct handoff from Home needs no further window update.
        // Ask Nickel to flush this cleanup before it queues more work.
        const bool opening = batching && tile.home && tile.deferred && tile.opening
                && !tile.opening->isVisible();
        const auto clean = repairPolicy(dark) | (opening ? bit(Qt::WA_KoboEpdScreenFlush) : 0);
        submit(QRegion(screen), { { screen, clean } });
        return;
    }
    previousDark = dark;
    // While a finger drags a selection or a handle, each step uses the direct
    // waveform, which only drives pixels to black or white and is much faster
    // than the text waveforms. Partial mode leaves unchanged pixels alone. It
    // bypasses the batch, whose merge knows only the text and image waveforms.
    // A page turn during the drag keeps its own refresh.
    if (kobalt::platform::annotationDragging(readerWindow) && !pageTurn && !direction) {
        keyboardPixels.clear();
        dragArea += region;
        nativeFlush(store, region, target, offset,
                    { { region.boundingRect(),
                        bit(Qt::WA_KoboEpdWfModeDirect) | bit(Qt::WA_KoboEpdUpdateModePartial)
                                | (dark ? bit(Qt::WA_KoboEpdFlagDarkMode) : 0) } });
        return;
    }
    if (!dragArea.isEmpty()) {
        // The direct waveform leaves grey text edges black or white. Redraw
        // what the drag touched once with the text waveform in full mode,
        // which also refreshes pixels that did not change.
        const QRegion area = std::exchange(dragArea, QRegion());
        if (!pageTurn && !direction)
            submit(area,
                   { { area.boundingRect(),
                       bit(Qt::WA_KoboEpdWfModeAutoText) | bit(Qt::WA_KoboEpdUpdateModeFull)
                               | (dark ? bit(Qt::WA_KoboEpdFlagDarkMode) : 0) } });
    }
    const QRegion annotationRepairs = pageAnimationPanel() == AnimationPanel::Color
            ? annotationRepair.damage(readerWindow, region, pageTurn || direction)
            : QRegion();
    if (!annotationRepairs.isEmpty()) {
        keyboardPixels.clear();
        if (pageTurn || direction) {
            // Nickel turns onto and away from coloured highlights with its
            // full-mode reading refresh, without a flash. Edits keep the cleanup.
            const QRect screen = readerWindow->rect();
            submit(QRegion(screen),
                   { { screen, ordinaryPolicy(dark) | bit(Qt::WA_KoboEpdScreenFlush) } });
            consumeAnnotationRepairs(readerWindow, QRegion(screen));
        } else {
            submit(region, { { region.boundingRect(), repairPolicy(dark) } });
            consumeAnnotationRepairs(readerWindow, annotationRepairs);
        }
        return;
    }
    constexpr auto autoText = bit(Qt::WA_KoboEpdWfModeAutoText),
                   gl16 = bit(Qt::WA_KoboEpdWfModeGL16), gck16 = bit(Qt::WA_KoboEpdWfModeGCK16),
                   darkFlag = bit(Qt::WA_KoboEpdFlagDarkMode);
    constexpr auto heuristic = bit(Qt::WA_KoboEpdUpdateModeHeuristic),
                   full = bit(Qt::WA_KoboEpdUpdateModeFull),
                   partialMode = bit(Qt::WA_KoboEpdUpdateModePartial);
    bool compatible = !flags.isEmpty();
    for (const auto &entry : flags) {
        const auto waveform = entry.second & (autoText | gl16 | gck16);
        const auto mode = entry.second & (heuristic | full | partialMode);
        // A dark cleanup must keep GCK16/full when Qt splits its damage.
        if (dark && waveform == gck16)
            compatible = false;
        if ((entry.second & ~(autoText | gl16 | gck16 | heuristic | full | partialMode | darkFlag))
            || (waveform != autoText && waveform != gl16 && waveform != gck16)
            || (mode != heuristic && mode != full && mode != partialMode)
            || bool(entry.second & darkFlag) != dark)
            compatible = false;
    }
    const bool ordinaryControls = std::all_of(flags.cbegin(), flags.cend(), [&](const auto &entry) {
        return (entry.second & ~(heuristic | full | partialMode))
                == (ordinaryPolicy(dark) & ~(heuristic | full | partialMode));
    });
    if (transitions.navigationDismissal && !pageTurn && !direction
        && refreshBackend(readerWindow) == RefreshBackend::Mtk
        && submitNavigationDismissal(
                flags, region, navigationRefreshRegion(readerWindow), ordinaryPolicy(dark),
                repairPolicy(dark), heuristic | full | partialMode, partialMode, full,
                bit(Qt::WA_KoboEpdScreenFlush),
                !dark && controlsRefresh(readerWindow).navigationDismissalPlain,
                [&](const QRegion &damage, const FlushFlags &policies) {
                    submit(damage, policies);
                }))
        return;
    if (transitions.opening && compatible && ordinaryControls
        && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
        keyboardPixels.clear();
        const QRect screen = readerWindow->rect();
        auto policy = ordinaryPolicy(dark);
        if (!dark && controlsRefresh(readerWindow).plain)
            policy = (policy & ~(heuristic | full)) | partialMode;
        submit(QRegion(screen), { { screen, policy } });
        return;
    }
    const QRect keyboardBounds = platform::keyboardBounds(readerWindow);
    const quint64 keyboardPolicy = compatible && ordinaryControls
            ? commonKeyboardPolicy(flags, heuristic | full | partialMode, full, heuristic)
            : 0;
    if (keyboardPolicy) {
        const bool keyboardOnly = std::all_of(flags.cbegin(), flags.cend(), [&](const auto &entry) {
            return keyboardBounds.contains(entry.first);
        });
        if (keyboardPixels.unchanged(dynamic_cast<QImage *>(store->paintDevice()), region,
                                     keyboardBounds, keyboardPolicy, keyboardOnly))
            return;
    } else {
        keyboardPixels.clear();
    }
    if (!dark && !pageTurn && !direction && compatible && ordinaryControls
        && refreshBackend(readerWindow) == RefreshBackend::Mtk
        && keyboardEditDamage(region, keyboardBounds,
                              platform::keyboardEditorBounds(readerWindow))) {
        const QRect bounds = region.boundingRect();
        const auto policy = (ordinaryPolicy(false) & ~(heuristic | full)) | partialMode;
        submit(QRegion(bounds), { { bounds, policy } });
        return;
    }
    const bool progressDamage = !progressUpdate.isEmpty()
            && progressUpdate.contains(region.boundingRect())
            && std::all_of(flags.cbegin(), flags.cend(),
                           [&](const auto &entry) { return progressUpdate.contains(entry.first); });
    auto submitControls = [&](const QRegion &damage, const FlushFlags &policies) {
        // Nickel can append a zero policy for the whole paint. It supplies
        // no waveform and must not split an ordinary i.MX control update.
        if (backend == RefreshBackend::Imx && !pageTurn && !direction && image.isEmpty()
            && (damage.rectCount() > 1 || policies.size() > 1) && !policies.isEmpty()) {
            const auto text = ordinaryPolicy(dark);
            const auto modes = heuristic | partialMode | full;
            if (std::all_of(policies.cbegin(), policies.cend(), [&](const auto &entry) {
                    return !entry.second || (entry.second & ~modes) == (text & ~modes);
                })) {
                const auto bounds = damage.boundingRect();
                submit(QRegion(bounds), { { bounds, text } });
                return;
            }
        }
        if (!dark && !pageTurn && !direction && compatible
            && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
            submitNavigationRefresh(policies, damage, navigationRefreshRegion(readerWindow),
                                    ordinaryPolicy(false), heuristic | full | partialMode,
                                    partialMode, bit(Qt::WA_KoboEpdScreenFlush),
                                    [&](const QRegion &part, const FlushFlags &selected) {
                                        submit(part, selected);
                                    });
        } else {
            submit(damage, policies);
        }
    };
    auto completedFlush = [&](const QRegion &damage, const FlushFlags &policies) {
        cancelPageAnimation();
        const bool strong = strongTurn && compatible && ordinaryControls;
        const auto fullReading = [&] {
            return (ordinaryPolicy(dark) & ~(partialMode | heuristic)) | full;
        };
        if (direction && compatible && policies.size() == 1
            && policies[0].second == ordinaryPolicy(dark)) {
            const auto mode = strong ? SweepMode::Full : SweepMode::Partial;
            // The sweep handles band submission. Skip Nickel's marker waits
            // only for animated text. Pictures and repairs keep tracking.
            if (submitPageTransition(
                        store, readerWindow, direction, dark, mode,
                        strong ? fullReading() : ordinaryPolicy(dark), repairPolicy(dark),
                        [&](const QRegion &parts, quint64 policy) {
                            FlushFlags selected;
                            // Submit now so the animation hook runs before the sweep is cancelled.
                            for (const auto &part : parts)
                                selected.append({ part, policy | bit(Qt::WA_KoboEpdScreenFlush) });
                            deliver(parts, selected);
                        },
                        bit(Qt::WA_KoboEpdFlagCanCollide)))
                return;
        }
        const bool fullScreenTurn = pageTurn && compatible
                && refreshBackend(readerWindow) == RefreshBackend::Mtk
                && pageNeedsFullUpdate(readerWindow, pageAnimationPanel() == AnimationPanel::Color);
        if (strong || fullScreenTurn) {
            const QRect rect = readerWindow->rect();
            submit(QRegion(rect), { { rect, fullReading() | bit(Qt::WA_KoboEpdScreenFlush) } });
            return;
        }
        const bool plainControls = !dark && controlsRefresh(readerWindow).plain;
        if (!dark && !pageTurn && !direction && progressDamage
            && refreshBackend(readerWindow) == RefreshBackend::Mtk && compatible
            && policies.size() == 1
            && (policies[0].second == ordinaryPolicy(false)
                || policies[0].second == ((ordinaryPolicy(false) & ~full) | heuristic))) {
            const quint64 policy = (policies[0].second & ~(heuristic | full)) | partialMode;
            submit(damage, { { policies[0].first, policy } });
            return;
        }
        if ((pageTurn || plainControls) && !direction && compatible
            && refreshBackend(readerWindow) == RefreshBackend::Mtk && !policies.isEmpty()
            && std::all_of(policies.cbegin(), policies.cend(), [&](const auto &entry) {
                   return entry.second == ordinaryPolicy(dark);
               })) {
            FlushFlags partial = policies;
            for (auto &entry : partial)
                entry.second = (entry.second & ~(heuristic | full)) | partialMode;
            submit(damage, partial);
            return;
        }
        // Edits inside an open appearance panel change a slider row or a
        // font sample. Partial mode updates only their changed pixels instead
        // of flashing the whole rectangle. Showing or hiding the whole panel,
        // and the page beside it, keep their policy.
        const QRect controls = controlsRefresh(readerWindow).partial;
        if (!dark && !pageTurn && !direction && compatible && !controls.isEmpty()
            && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
            FlushFlags partial = policies;
            bool changed = false;
            for (auto &entry : partial) {
                const bool text = entry.second == ordinaryPolicy(false)
                        || entry.second == ((ordinaryPolicy(false) & ~full) | heuristic);
                if (text && controls.contains(entry.first) && entry.first != controls) {
                    entry.second = (entry.second & ~(heuristic | full)) | partialMode;
                    changed = true;
                }
            }
            if (changed) {
                submitControls(damage, partial);
                return;
            }
        }
        if (pageTurn && !direction && compatible
            && refreshBackend(readerWindow) != RefreshBackend::Mtk && policies.size() == 1
            && policies[0].second == ordinaryPolicy(dark)) {
            // Older and unknown backends keep their reading policy over the whole screen.
            const QRect screen = readerWindow->rect();
            submit(QRegion(screen), { { screen, policies[0].second } });
            return;
        }
        submitControls(damage, policies);
    };
    QRegion policyCoverage;
    bool uniform = compatible && (region.rectCount() > 1 || flags.size() > 1);
    const QRect bounds = region.boundingRect();
    if (uniform) {
        for (const auto &entry : flags) {
            uniform = uniform && entry.second == flags[0].second && !entry.first.isEmpty()
                    && bounds.contains(entry.first);
            policyCoverage += entry.first;
        }
    }
    if (uniform && region.subtracted(policyCoverage).isEmpty()) {
        // Adjacent widget damage can form one QRegion rectangle while the
        // flag table still has several. Qt has finished painting all of them.
        // Merge here, before MTK submits each rectangle separately. No timer,
        // retained backing-store pointer or later frame is needed.
        const auto defaultText = autoText | heuristic | (dark ? darkFlag : 0);
        const auto policy = flags[0].second == defaultText ? ordinaryPolicy(dark) : flags[0].second;
        // Page transitions keep one rectangle for their existing refresh policy.
        // UI damage keeps one rectangle per panel so unchanged gaps are not refreshed.
        const QRect keyboard = platform::keyboardBounds(readerWindow);
        const bool keyboardDamage = !keyboard.isEmpty() && keyboard.contains(bounds);
        QRegion damage;
        FlushFlags selected;
        if (pageTurn || direction || keyboardDamage
            || refreshBackend(readerWindow) != RefreshBackend::Mtk) {
            damage = bounds;
            selected.append({ bounds, policy });
        } else {
            for (const auto &part : panelDamage(readerWindow, pageWidget, region, keyboardBounds)) {
                damage += part;
                selected.append({ part, policy });
            }
        }
        completedFlush(damage, selected);
        return;
    }
    if (compatible && !pageTurn && !direction && refreshBackend(readerWindow) == RefreshBackend::Mtk
        && region.rectCount() > 1 && region.subtracted(policyCoverage).isEmpty()) {
        // Qt can include a window-sized policy rectangle even when its damage
        // has a gap. Submit each panel's painted region with policies clipped to it.
        for (const auto &part : panelDamage(readerWindow, pageWidget, region, keyboardBounds)) {
            FlushFlags selected;
            for (const auto &entry : flags) {
                const QRect clipped = entry.first.intersected(part);
                if (!clipped.isEmpty() && !selected.contains({ clipped, entry.second }))
                    selected.append({ clipped, entry.second });
            }
            completedFlush(QRegion(part), selected);
        }
        return;
    }
    completedFlush(region, flags);
}

static void applyReaderPolicy(quint64 &flags, const QRect &rect)
{
    if (!rect.isEmpty() && qApp && QThread::currentThread() == qApp->thread()
        && (!readerWindow || !readerHandle(readerWindow)
            || (readerWindow->isWindow() ? !readerHandle(readerWindow)->isVisible()
                                         : !readerOwnsScreen())
            || (flushingWindow && handoffRefresh(readerWindow).sleepHandoff))
        && SleepRefresh::take(flushingWindow, rect, readerWindow)) {
        flags = bit(Qt::WA_KoboEpdWfModeGC16) | bit(Qt::WA_KoboEpdUpdateModeFull);
        return;
    }
    // MTK composes sleep during QWindow::hide(), before QWidget's visibility
    // changes. It can reuse the removed reader's dirty flags. Replace those
    // flags only after the native window has left the compositor's stack.
    if (qApp && QThread::currentThread() == qApp->thread() && readerWindow
        && readerWindow->isWindow() && readerWindow->windowHandle()
        && !readerWindow->windowHandle()->isVisible()
        && (handoffRefresh(readerWindow).sleepCleanPending
            || handoffRefresh(readerWindow).exitCleanPending)
        && rect == readerWindow->rect()) {
        setSleepCleanPending(readerWindow, false);
        setExitCleanPending(readerWindow, false);
        flags = bit(Qt::WA_KoboEpdWfModeGC16) | bit(Qt::WA_KoboEpdUpdateModeFull);
        return;
    }
    constexpr quint64 collide = quint64(1)
            << (Qt::WA_KoboEpdFlagCanCollide - Qt::WA_KoboEpdFlagsStart);
    if (flags != 0 && flags != collide)
        return;
    if (!qApp || QThread::currentThread() != qApp->thread() || !readerWindow
        || !readerWindow->isVisible())
        return;
    if (readerWindow->isWindow()) {
        // The reader's own modal window, or a modal dialog of the reader.
        auto *active = QApplication::activeModalWidget();
        while (active && active != readerWindow)
            active = active->parentWidget();
        if (!active)
            return;
    } else if (!readerOwnsScreen()) {
        return;
    }
    // Merged adjacent rectangles can miss Kobo's per-widget flag table. Only
    // repair that empty/default result while our modal reader owns the screen.
    // Explicit clean refreshes and every native window keep their own flags.
    flags |= (quint64(1) << (Qt::WA_KoboEpdWfModeAutoText - Qt::WA_KoboEpdFlagsStart))
            | (quint64(1) << (Qt::WA_KoboEpdUpdateModeHeuristic - Qt::WA_KoboEpdFlagsStart));
    if (ui::WidgetTheme::locallyDark(readerWindow))
        flags |= quint64(1) << (Qt::WA_KoboEpdFlagDarkMode - Qt::WA_KoboEpdFlagsStart);
}

void lookupReaderRefreshFlags(void *screen, quint64 &flags, const QRect &rect)
{
    nativeRefreshFlags(screen, flags, rect);
    applyReaderPolicy(flags, rect);
    if (!qApp || QThread::currentThread() != qApp->thread() || rect.isEmpty())
        return;
    // The compositor can replace a submitted policy, or look up a full
    // cover later, when the modal reader hides. Never retain a preview.
    if (pendingSleepFrame
        && SleepRefresh::matchesFrame(pendingSleepFrame, flushingWindow, rect, readerWindow)) {
        if (paintedImage == pendingSleepFrame)
            paintedImage.clear();
        pendingSleepFrame.clear();
        flags |= orderedDither;
    } else if (flushingImage.intersects(rect)) {
        flags |= orderedDither;
    }
}

namespace {
void applyTextPolicy(QWidget *widget)
{
    if (qobject_cast<QPushButton *>(widget))
        widget->setFocusPolicy(Qt::NoFocus);
    for (int attribute = Qt::WA_KoboEpdUpdateModeHeuristic; attribute <= Qt::WA_KoboEpdWfModeGLK16;
         ++attribute)
        widget->setAttribute(static_cast<Qt::WidgetAttribute>(attribute), false);
    widget->setAttribute(Qt::WA_KoboEpdWfModeAutoImage, false);
    widget->setAttribute(Qt::WA_KoboEpdWfModeAutoText);
    widget->setAttribute(Qt::WA_KoboEpdUpdateModeHeuristic);
    widget->setAttribute(Qt::WA_KoboEpdFlagDarkMode,
                         ui::WidgetTheme::locallyDark(platform::readerRoot(widget)));
}

void applyPagePolicy(QWidget *widget, bool clean)
{
    const bool dark = ui::WidgetTheme::locallyDark(platform::readerRoot(widget));
    pageWidget = widget;
    const auto chosen = clean ? repairPolicy(dark) : ordinaryPolicy(dark);
    for (int attribute = Qt::WA_KoboEpdUpdateModeHeuristic; attribute <= Qt::WA_KoboEpdWfModeGLK16;
         ++attribute)
        widget->setAttribute(static_cast<Qt::WidgetAttribute>(attribute), false);
    widget->setAttribute(Qt::WA_KoboEpdWfModeAutoImage, clean);
    widget->setAttribute(Qt::WA_KoboEpdWfModeAutoText, !clean);
    for (const auto mode : { Qt::WA_KoboEpdUpdateModeHeuristic, Qt::WA_KoboEpdUpdateModePartial,
                             Qt::WA_KoboEpdUpdateModeFull })
        widget->setAttribute(mode, bool(chosen & bit(mode)));
    widget->setAttribute(Qt::WA_KoboEpdFlagDarkMode, dark);
}
} // namespace

void prepareImagePaint(QWidget *widget, QPainter &, ImageSurface image)
{
    if (image == ImageSurface::ViewerSettled) {
        // A gesture and its blue-noise replacement can share a single flush.
        if (paintedImage == widget)
            paintedImage.clear();
        return;
    }
    if (image == ImageSurface::SleepFrame) {
        // Home can show a sleep image before the first book opens.
        installPageAnimationHook();
        sleepFrame = widget;
    }
    const auto backend = refreshBackend(readerWindow);
    if (backend == RefreshBackend::Imx) {
        const auto platform = qgetenv("PLATFORM");
        if (platform != "mx6sll-ntx" && platform != "mx6sll-tolino")
            return;
    } else if (backend != RefreshBackend::Mtk) {
        return;
    }
    paintedImage = widget;
    if (image == ImageSurface::SleepFrame && backend == RefreshBackend::Mtk && nativeRefreshFlags)
        pendingSleepFrame = widget;
}

void requestRefresh(QWidget *widget, RefreshIntent intent)
{
    switch (intent) {
    case RefreshIntent::UiText:
        applyTextPolicy(widget);
        break;
    case RefreshIntent::ReadingPage:
    case RefreshIntent::ReadingText:
    case RefreshIntent::CleanPage:
        applyPagePolicy(widget, intent == RefreshIntent::CleanPage);
        break;
    }
}
} // namespace kobalt::platform

extern "C" __attribute__((visibility("default"))) void
kobalt_refresh_flags(void *screen, quint64 &flags, const QRect &rect)
{
    kobalt::platform::lookupReaderRefreshFlags(screen, flags, rect);
}

extern "C" __attribute__((visibility("default"))) void
kobalt_reader_flush(QBackingStore *store, const QRegion &region, QWindow *target,
                    const QPoint &offset, const kobalt::platform::FlushFlags &flags)
{
    kobalt::DiagnosticOperation operation("display-flush");
    kobalt::platform::flushReader(store, region, target, offset, flags);
}
