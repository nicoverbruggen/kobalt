#include "support/diagnostics.h"
#include "platform/api/keyboard_state.h"
#include "ui/style/widget_theme.h"
#include "platform/api/reader_root.h"
#include "../display/annotation_damage.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "refresh.h"
#include "hosts/kobo/display/single_update.h"
#include "hosts/kobo/display/page_animation.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "hosts/kobo/display/panel_damage.h"
#include "hosts/kobo/display/navigation_refresh.h"
#include "hosts/kobo/display/page_animation_hook.h"
#include "hosts/kobo/display/page_transition.h"
#include "hosts/kobo/display/refresh_policy.h"
#include "hosts/kobo/display/reader_screen.h"
#include "hosts/kobo/display/sleep_refresh.h"
#include <QApplication>
#include <QBackingStore>
#include <QDialog>
#include <QElapsedTimer>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QThread>
#include <QVariant>
#include <QWidget>
#include <utility>
#include <QWindow>
#include <QSettings>
#include <algorithm>
#include <functional>
#include <dlfcn.h>
#include <limits>

// Firmware 4's platform plugin turns Kobo widget attributes into a policy for
// each flushed rectangle: bit (attribute - 128). The Qt 5.2 SDK headers name
// the attributes up to 139. On 4.46.23836, 134 selects GC16 (2), 137 GL16 (3),
// 138 REAGL (4), and 140/141 the dark waveforms (8/9). Attributes 130/131
// select partial/full updates. Do not use firmware 5's separate dark-mode flag.
namespace kobalt::platform {
Flush nativeFlush = nullptr;
Flush32 nativeFlush32 = nullptr;

namespace {
constexpr quint64 bit(int attribute)
{
    return quint64(1) << (attribute - 128);
}

constexpr quint64 heuristic = bit(129), partialMode = bit(130), full = bit(131),
                  automatic = bit(132), direct = bit(133), gc16 = bit(134), gl16 = bit(137),
                  glr16 = bit(138), gck16 = bit(140), glkw16 = bit(141), darkFlag = bit(164),
                  autoImage = bit(165), autoText = bit(166);
// Both 4.38 and 4.46 use attribute 149 for ordered dithering. The older
// Qt 5.2 SDK enum predates two waveform entries, so use the firmware bit.
constexpr quint64 orderedDither = bit(149);
QPointer<QWidget> readerWindow, pageWidget, paintedImage, sleepFrame;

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

ImxCapabilities imxCapabilities()
{
    if (const auto *selected = dynamic_cast<const ImxCapabilities *>(readerWindow.data()))
        return *selected;
    static const ImxCapabilities capabilities = [] {
        ImxCapabilities result;
        using Instance = QObject *(*)();
        using Supports = bool (*)(const QObject *);
        const auto instance = reinterpret_cast<Instance>(
                dlsym(RTLD_DEFAULT, "_ZN15HardwareFactory14sharedInstanceEv"));
        const auto hardware = instance ? instance() : nullptr;
        if (!hardware)
            return result;
        // Call exported implementations only on their verified QObject class.
        // Their bodies access native members; base-class symbols are not dispatchers.
        if (hardware->inherits("iMX508Netronix")) {
            const auto supports = reinterpret_cast<Supports>(
                    dlsym(RTLD_DEFAULT, "_ZNK14iMX508Netronix21supportsRegalWaveformEv"));
            QSettings settings("/mnt/onboard/.kobo/Kobo/Kobo eReader.conf", QSettings::IniFormat);
            result.regal = supports && supports(hardware)
                    && !settings.value("Reading/DisableRegal", false).toBool();
        }
        if (hardware->inherits("iMX6Netronix")) {
            const auto supports = reinterpret_cast<Supports>(
                    dlsym(RTLD_DEFAULT, "_ZNK12iMX6Netronix23supportsEclipseWaveformEv"));
            result.eclipse = supports && supports(hardware);
        }
        return result;
    }();
    return capabilities;
}

quint64 ordinaryPolicy(bool dark, bool wide = true)
{
    const auto backend = refreshBackend(readerWindow);
    if (backend == RefreshBackend::Mtk && wide)
        return autoText | full | (dark ? darkFlag : 0);
    if (backend == RefreshBackend::Imx) {
        const auto supported = imxCapabilities();
        return (dark ? (supported.eclipse ? glkw16 : automatic)
                     : (supported.regal ? glr16 : automatic))
                | partialMode;
    }
    if (backend == RefreshBackend::Mtk)
        return (dark ? glkw16 : glr16) | full;
    return automatic | heuristic;
}

quint64 repairPolicy(bool dark, bool wide = true)
{
    const auto backend = refreshBackend(readerWindow);
    if (wide && backend == RefreshBackend::Mtk)
        return autoImage | full | (dark ? darkFlag : 0);
    if (backend == RefreshBackend::Imx)
        return (dark && imxCapabilities().eclipse ? gck16 : gc16) | full;
    return (dark ? gck16 : gc16) | full;
}

quint64 pagePolicy = 0;
bool previousDark = false;
// The area that a selection drag drew with the direct waveform.
QRegion dragArea;
KeyboardRefreshCache keyboardPixels;
AnnotationRepair annotationRepair;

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
    return refreshBackend(dialog->parentWidget()) != RefreshBackend::Unknown;
}

bool readerOwnsScreen()
{
    return qApp && QThread::currentThread() == qApp->thread()
            && platform::readerOwnsScreen(readerWindow);
}

// My Books clears a pressed row or tile with an ordinary update. Home uses
// the same direct policy for both paints of the cover on 4.38 and 4.46.
// Let the reader replace the highlight. Clearing it can block the UI thread.
constexpr quint64 immediate = bit(128);
constexpr quint64 canCollide = bit(151);
constexpr quint64 homeCover = immediate | direct | canCollide;

struct OpeningFeedback
{
    QPointer<QWindow> window;
    QElapsedTimer painted;
    QRect area;
    bool home = false;
    QPointer<QDialog> loading;
    bool deferred = false;
};

OpeningFeedback feedback;

bool deferBookRelease(QWindow *window, const QRegion &region, const FlushFlags &flags)
{
    if (feedback.deferred)
        return false;
    const auto area = region.boundingRect();
    const bool single =
            window && region.rectCount() == 1 && !flags.isEmpty() && flags.first().first == area;
    // Home also sends an ordinary policy for the very same cover.
    const bool home = single && flags.first().second == homeCover && flags.size() == 2
            && flags.last().first == area && !flags.last().second;
    // Only the first flush after Kobalt accepts the book can replace the
    // highlight. Never drop another policy or a change outside that area.
    if (feedback.loading) {
        auto *parent = feedback.loading->parentWidget();
        const bool release =
                feedback.home ? home : single && flags.size() == 1 && !flags.first().second;
        if (release && window == feedback.window && area == feedback.area
            && !feedback.loading->isVisible() && parent && parent == QApplication::activeWindow()
            && parent->windowHandle() == window) {
            feedback.deferred = true;
            return true;
        }
        feedback = {};
        return false;
    }
    // Always deliver the press, including policies for child widgets.
    if (single && (flags.first().second == immediate || home)
        && area.height() < window->height() / 2 && !readerOwnsScreen()) {
        feedback.window = window;
        feedback.area = area;
        feedback.home = home;
        feedback.painted.start();
    } else if (feedback.window)
        feedback = {};
    return false;
}
} // namespace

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

void beginOpeningFeedback(QDialog *loading, const QElapsedTimer &press)
{
    auto *parent = loading ? loading->parentWidget() : nullptr;
    if (parent && feedback.window && feedback.window == parent->windowHandle() && press.isValid()
        && feedback.painted.isValid() && !(feedback.painted < press)
        && refreshBackend(parent) != RefreshBackend::Unknown)
        feedback.loading = loading;
    else
        feedback = {};
}

void endOpeningFeedback(bool presented)
{
    const auto previous = std::exchange(feedback, OpeningFeedback{});
    if (!presented && previous.deferred && previous.loading) {
        auto *parent = previous.loading->parentWidget();
        if (parent && previous.window && parent->windowHandle() == previous.window)
            parent->update(previous.area);
    }
}

void setReaderRefreshWindow(QWidget *widget)
{
    pendingRotationSize = {};
    if (widget)
        installPageAnimationHook();
    cancelPageAnimation();
    keyboardPixels.clear();
    annotationRepair = {};
    readerWindow = widget;
    pageWidget.clear();
    pagePolicy = 0;
    previousDark = false;
    dragArea = QRegion();
}

template <class Submit>
static void flushReaderUsing(QBackingStore *store, const QRegion &region, QWindow *target,
                             const QPoint &offset, const FlushFlags &flags, Submit flush,
                             bool wide = true)
{
    // The new backing store now contains painted pixels, even if libkobo
    // skipped its usual empty frame. Never suppress this flush.
    pendingRotationSize = {};
    cancelPageAnimation();
    if (qApp && QThread::currentThread() == qApp->thread() && readerWindow
        && ((handoffRefresh(readerWindow).preparingHandoff
             && store->window() != readerHandle(readerWindow))
            || (handoffRefresh(readerWindow).preparingWake
                && store->window() == readerHandle(readerWindow)))
        && (!target || target == store->window()) && offset.isNull())
        return;
    if (!qApp || QThread::currentThread() != qApp->thread()) {
        flush(region, flags);
        return;
    }
    auto *window = store->window();
    // Apply this after text policy replacement, MTK batching and the optional
    // full sleep cleanup. None of those should change how the image is shaded.
    const QRect image =
            offset.isNull() && (!target || target == window) ? takePaintedImage(window) : QRect();
    auto deliver = [&](const QRegion &damage, const FlushFlags &chosen) {
        if (image.isEmpty() || !damage.intersects(image)) {
            flush(damage, chosen);
            return;
        }
        FlushFlags shaded = chosen;
        if (shaded.isEmpty())
            for (const auto &part : damage.rects())
                shaded.append({ part, 0 });
        for (auto &entry : shaded)
            if (entry.first.intersects(image))
                entry.second |= orderedDither;
        flush(damage, shaded);
    };
    const bool yielding = readerWindow && handoffRefresh(readerWindow).sleepHandoff;
    const bool stockCleanup = yielding && handoffRefresh(readerWindow).sleepCleanPending;
    if (window && nickelsFlush(readerWindow, window) && (!target || target == window)
        && offset.isNull() && !region.isEmpty()
        && (stockCleanup
            || SleepRefresh::take(window, {}, yielding ? readerWindow.data() : nullptr))) {
        if (stockCleanup)
            setSleepCleanPending(readerWindow, false);
        feedback = {};
        keyboardPixels.clear();
        const QRect screen(QPoint(), window->size());
        deliver(QRegion(screen), { { screen, gc16 | full } });
        return;
    }
    if (deferBookRelease((!target || target == window) && offset.isNull() ? window : nullptr,
                         region, flags))
        return;
    if (image.isEmpty() && (!target || target == window) && offset.isNull()
        && directOpeningLogo(window, region)) {
        deliver(region, { { region.boundingRect(), direct | partialMode } });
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
        const bool darkUpdate = readerWindow && ui::WidgetTheme::locallyDark(readerWindow);
        UpdateBits bits;
        bits.waveforms = automatic | autoText | autoImage | glr16 | glkw16 | gl16 | gc16 | gck16;
        bits.cleanups = autoImage | gc16 | gck16;
        bits.modes = heuristic | full | partialMode;
        bits.full = full;
        bits.partial = partialMode;
        bits.text = ordinaryPolicy(darkUpdate, wide) & bits.waveforms;
        bits.kept = darkFlag | bit(128);
        for (const auto &call : singleUpdate(batch, bits))
            deliver(call.first, call.second);
    } };

    const int direction = refresh.animationDirection;
    const QRect &progressUpdate = refresh.progressDamage;
    const bool pageTurn = refresh.pageTurn;
    const bool dark = ui::WidgetTheme::locallyDark(readerWindow);
    const auto transitions = takeControlTransitions(readerWindow);
    if (refresh.clean || (dark && !previousDark)) {
        keyboardPixels.clear();
        // Clear the entire panel, including UI remnants. Entering dark mode
        // always does this.
        previousDark = dark;
        clearAnnotationRepairs(readerWindow);
        const QRect screen = readerWindow->rect();
        // A quick Home opening has no dialog to hide. Submit its first
        // page now instead of waiting for Nickel's next batch.
        const bool opening = feedback.home && feedback.deferred && feedback.loading
                && !feedback.loading->isVisible();
        const auto clean = repairPolicy(dark, wide) | (opening ? immediate : 0);
        submit(QRegion(screen), { { screen, clean } });
        return;
    }
    previousDark = dark;
    // While a finger drags a selection or a handle, each step uses the direct
    // waveform, which only drives pixels to black or white and is much faster
    // than the text waveforms. Partial mode leaves unchanged pixels alone.
    // A page turn during the drag keeps its own refresh.
    if (kobalt::platform::annotationDragging(readerWindow) && !pageTurn && !direction) {
        keyboardPixels.clear();
        dragArea += region;
        deliver(region, { { region.boundingRect(), direct | partialMode } });
        return;
    }
    if (!dragArea.isEmpty()) {
        // The direct waveform leaves grey text edges black or white. Redraw
        // what the drag touched once with the text waveform in full mode,
        // which also refreshes pixels that did not change.
        const QRegion area = std::exchange(dragArea, QRegion());
        if (!pageTurn && !direction) {
            const auto text = ordinaryPolicy(dark, false) & (automatic | glr16 | glkw16 | gl16);
            submit(area, { { area.boundingRect(), (text == automatic ? gl16 : text) | full } });
        }
    }
    const QRegion annotationRepairs = pageAnimationPanel() == AnimationPanel::Color
            ? annotationRepair.damage(readerWindow, region, pageTurn || direction)
            : QRegion();
    if (!annotationRepairs.isEmpty()) {
        keyboardPixels.clear();
        if (wide && (pageTurn || direction)) {
            // Nickel turns onto and away from coloured highlights with its
            // full-mode reading refresh, without a flash. Edits keep the cleanup.
            const QRect screen = readerWindow->rect();
            submit(QRegion(screen), { { screen, ordinaryPolicy(dark, wide) | bit(128) } });
            consumeAnnotationRepairs(readerWindow, QRegion(screen));
        } else {
            submit(region, { { region.boundingRect(), repairPolicy(dark, wide) } });
            consumeAnnotationRepairs(readerWindow, annotationRepairs);
        }
        return;
    }
    // Firmware 4 does not take the page widget's attributes into the rectangle
    // policy: a page turn arrives with the controls' automatic policy. Give
    // the page's own rectangles the policy pageRefresh chose.
    FlushFlags policies = flags;
    const QRect keyboardBounds = platform::keyboardBounds(readerWindow);
    for (auto &entry : policies)
        entry.second = completeKeyboardWaveform(entry.first, keyboardBounds, entry.second,
                                                ordinaryPolicy(dark, wide),
                                                heuristic | full | partialMode);
    if (pageWidget && pageWidget->isVisible() && pagePolicy) {
        for (auto &entry : policies) {
            // Controls can lie over the page. Only a rectangle whose centre
            // shows the page widget itself is a page update.
            const auto *shown = readerWindow->childAt(entry.first.center());
            if (shown && (shown == pageWidget || pageWidget->isAncestorOf(shown)))
                entry.second = pagePolicy;
        }
    }
    if (!wide)
        for (auto &entry : policies) {
            if (entry.second & autoImage)
                entry.second = repairPolicy(dark, false);
            else if (entry.second & autoText)
                entry.second = ordinaryPolicy(dark, false);
        }
    // Firmware 5's controls ask for Auto Text, which its platform resolves to
    // the REAGL text waveforms. Firmware 4's automatic waveform leaves the
    // choice to the driver instead, so name the same text waveform here.
    for (auto &entry : policies)
        if (entry.second & automatic) {
            const auto mode = entry.second & (heuristic | full | partialMode);
            entry.second = ordinaryPolicy(dark, wide);
            if (mode == heuristic && refreshBackend(readerWindow) != RefreshBackend::Imx)
                entry.second = (entry.second & ~(heuristic | full | partialMode)) | heuristic;
        }
    // Firmware 4's Qt lists a rectangle more than once. Keep one entry each,
    // after the changes above have made equal entries equal.
    {
        FlushFlags unique;
        for (const auto &entry : policies)
            if (!unique.contains(entry))
                unique.append(entry);
        policies = unique;
    }
    bool compatible = !policies.isEmpty();
    for (const auto &entry : policies) {
        // Kobalt's controls use the automatic waveform, as firmware 5's use Auto Text.
        const auto waveform = entry.second & (automatic | autoText | glr16 | glkw16 | gl16 | gck16);
        const auto mode = entry.second & (heuristic | full | partialMode);
        // A dark cleanup must keep GCK16/full when Qt splits its damage.
        if (dark && waveform == gck16)
            compatible = false;
        if ((entry.second
             & ~(automatic | glr16 | glkw16 | gl16 | gck16 | autoText | darkFlag | heuristic | full
                 | partialMode))
            || (waveform != automatic && waveform != autoText && waveform != glr16
                && waveform != glkw16 && waveform != gl16 && waveform != gck16)
            || (mode != heuristic && mode != full && mode != partialMode))
            compatible = false;
    }
    const bool ordinaryControls =
            std::all_of(policies.cbegin(), policies.cend(), [&](const auto &entry) {
                return (entry.second & ~(heuristic | full | partialMode))
                        == (ordinaryPolicy(dark, wide) & ~(heuristic | full | partialMode));
            });
    if (transitions.navigationDismissal && !pageTurn && !direction
        && refreshBackend(readerWindow) == RefreshBackend::Mtk
        && submitNavigationDismissal(
                policies, region, navigationRefreshRegion(readerWindow), ordinaryPolicy(dark, wide),
                repairPolicy(dark, wide), heuristic | full | partialMode, partialMode, full,
                bit(128), !dark && controlsRefresh(readerWindow).navigationDismissalPlain, submit))
        return;
    if (transitions.opening && compatible && ordinaryControls
        && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
        keyboardPixels.clear();
        const QRect screen = readerWindow->rect();
        auto policy = ordinaryPolicy(dark, wide);
        if (!dark && controlsRefresh(readerWindow).plain)
            policy = (policy & ~(heuristic | full)) | partialMode;
        submit(QRegion(screen), { { screen, policy } });
        return;
    }
    const quint64 keyboardPolicy = compatible && ordinaryControls
            ? commonKeyboardPolicy(policies, heuristic | full | partialMode, full, heuristic)
            : 0;
    if (keyboardPolicy) {
        const bool keyboardOnly =
                std::all_of(policies.cbegin(), policies.cend(), [&](const auto &entry) {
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
        const auto policy = (ordinaryPolicy(false, wide) & ~(heuristic | full)) | partialMode;
        submit(QRegion(bounds), { { bounds, policy } });
        return;
    }
    if (!dark && !pageTurn && !direction && compatible && ordinaryControls
        && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
        // Typing with Nickel's keyboard: refresh the edited text in partial
        // mode, as Nickel refreshes its own keys, not every pixel of the field.
        const auto *editor = QApplication::focusWidget();
        if (editor && platform::nativeKeyboardEditor(editor) && editor->isVisible()
            && readerWindow->isAncestorOf(editor))
            partialEditorPolicies(policies,
                                  QRect(editor->mapTo(readerWindow, QPoint()), editor->size()),
                                  heuristic | full | partialMode, partialMode);
    }
    const bool progressDamage = !progressUpdate.isEmpty()
            && progressUpdate.contains(region.boundingRect())
            && std::all_of(policies.cbegin(), policies.cend(),
                           [&](const auto &entry) { return progressUpdate.contains(entry.first); });
    auto submitControls = [&](const QRegion &damage, const FlushFlags &chosen) {
        // Nickel can append a zero policy for the whole paint. It supplies
        // no waveform and must not split an ordinary i.MX control update.
        if (backend == RefreshBackend::Imx && !pageTurn && !direction && image.isEmpty()
            && (damage.rectCount() > 1 || chosen.size() > 1) && !chosen.isEmpty()) {
            const auto text = ordinaryPolicy(dark, wide);
            const auto modes = heuristic | partialMode | full;
            if (std::all_of(chosen.cbegin(), chosen.cend(), [&](const auto &entry) {
                    return !entry.second || (entry.second & ~modes) == (text & ~modes);
                })) {
                const auto bounds = damage.boundingRect();
                submit(QRegion(bounds), { { bounds, text } });
                return;
            }
        }
        if (!dark && !pageTurn && !direction && compatible
            && refreshBackend(readerWindow) == RefreshBackend::Mtk) {
            submitNavigationRefresh(chosen, damage, navigationRefreshRegion(readerWindow),
                                    ordinaryPolicy(false, wide), heuristic | full | partialMode,
                                    partialMode, bit(128), submit);
        } else {
            submit(damage, chosen);
        }
    };
    auto completedFlush = [&](const QRegion &damage, const FlushFlags &chosen) {
        cancelPageAnimation();
        const bool strong = strongTurn && compatible && ordinaryControls;
        const auto fullReading = [&] {
            return (ordinaryPolicy(dark, wide) & ~(partialMode | heuristic)) | full;
        };
        // Policy width selects the Qt ABI, not whether the display can sweep.
        if (direction && compatible && chosen.size() == 1
            && chosen[0].second == ordinaryPolicy(dark, wide)) {
            const auto mode = strong ? SweepMode::Full : SweepMode::Partial;
            // The sweep handles band submission. Skip Nickel's marker waits
            // only for animated text. Pictures and repairs keep tracking.
            if (submitPageTransition(
                        store, readerWindow, direction, dark, mode,
                        strong ? fullReading() : ordinaryPolicy(dark, wide),
                        repairPolicy(dark, wide),
                        [&](const QRegion &parts, quint64 policy) {
                            // Disp needs an explicit regional reading waveform for the sweep.
                            // Keep automatic selection for ordinary turns and image updates.
                            if ((policy & canCollide)
                                && pageAnimationPanel() == AnimationPanel::Allwinner)
                                policy = (dark ? glkw16 : glr16) | partialMode | canCollide;
                            FlushFlags selected;
                            // Submit now so the animation hook runs before the sweep is cancelled.
                            for (const auto &part : parts.rects())
                                selected.append({ part, policy | bit(128) });
                            deliver(parts, selected);
                        },
                        canCollide))
                return;
        }
        const bool fullScreenTurn = wide && pageTurn && compatible
                && refreshBackend(readerWindow) == RefreshBackend::Mtk
                && pageNeedsFullUpdate(readerWindow, pageAnimationPanel() == AnimationPanel::Color);
        if (strong || fullScreenTurn) {
            const QRect rect = readerWindow->rect();
            submit(QRegion(rect), { { rect, fullReading() | bit(128) } });
            return;
        }
        const bool plainControls = !dark && controlsRefresh(readerWindow).plain;
        if (!dark && !pageTurn && !direction && progressDamage
            && refreshBackend(readerWindow) == RefreshBackend::Mtk && compatible
            && chosen.size() == 1 && progressUpdate.contains(damage.boundingRect())
            && (chosen[0].second == ordinaryPolicy(false, wide)
                || chosen[0].second == ((ordinaryPolicy(false, wide) & ~full) | heuristic))) {
            const quint64 policy = (chosen[0].second & ~(heuristic | full)) | partialMode;
            submit(damage, { { chosen[0].first, policy } });
            return;
        }
        if ((pageTurn || plainControls) && !direction && compatible
            && refreshBackend(readerWindow) == RefreshBackend::Mtk && !chosen.isEmpty()
            && std::all_of(chosen.cbegin(), chosen.cend(), [&](const auto &entry) {
                   return entry.second == ordinaryPolicy(dark, wide);
               })) {
            FlushFlags partial = chosen;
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
            FlushFlags partial = chosen;
            bool changed = false;
            for (auto &entry : partial) {
                const bool text = entry.second == ordinaryPolicy(false, wide)
                        || entry.second == ((ordinaryPolicy(false, wide) & ~full) | heuristic);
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
            && refreshBackend(readerWindow) != RefreshBackend::Mtk && chosen.size() == 1
            && chosen[0].second == ordinaryPolicy(dark, wide)) {
            // Older and unknown backends keep their reading policy over the whole screen.
            const QRect screen = readerWindow->rect();
            submit(QRegion(screen), { { screen, chosen[0].second } });
            return;
        }
        submitControls(damage, chosen);
    };
    QRegion policyCoverage;
    bool uniform = compatible && (region.rectCount() > 1 || policies.size() > 1);
    const QRect bounds = region.boundingRect();
    if (uniform) {
        for (const auto &entry : policies) {
            uniform = uniform && entry.second == policies[0].second && !entry.first.isEmpty()
                    && bounds.contains(entry.first);
            policyCoverage += entry.first;
        }
    }
    if (uniform && region.subtracted(policyCoverage).isEmpty()) {
        // Adjacent widget damage can form one QRegion rectangle while the
        // flag table still has several. Qt has finished painting all of them.
        // Merge here, before MTK submits each rectangle separately.
        const auto policy = policies[0].second == ((ordinaryPolicy(dark, wide) & ~full) | heuristic)
                ? ordinaryPolicy(dark, wide)
                : policies[0].second;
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
            for (const auto &entry : policies) {
                const QRect clipped = entry.first.intersected(part);
                if (!clipped.isEmpty() && !selected.contains({ clipped, entry.second }))
                    selected.append({ clipped, entry.second });
            }
            completedFlush(QRegion(part), selected);
        }
        return;
    }
    completedFlush(region, policies);
}

void flushReader(QBackingStore *store, const QRegion &region, QWindow *target, const QPoint &offset,
                 const FlushFlags &flags)
{
    flushReaderUsing(store, region, target, offset, flags,
                     [&](const QRegion &damage, const FlushFlags &chosen) {
                         nativeFlush(store, damage, target, offset, chosen);
                     });
}

void flushReader32(QBackingStore *store, const QRegion &region, QWindow *target,
                   const QPoint &offset, const FlushFlags32 &flags)
{
    FlushFlags widened;
    for (const auto &entry : flags)
        widened.append({ entry.first, quint64(entry.second) });
    flushReaderUsing(
            store, region, target, offset, widened,
            [&](const QRegion &damage, const FlushFlags &chosen) {
                FlushFlags32 narrowed;
                for (const auto &entry : chosen) {
                    // A future policy may use bits that this firmware cannot carry.
                    // Keep its original request rather than truncate that policy.
                    if (entry.second > std::numeric_limits<quint32>::max()) {
                        nativeFlush32(store, region, target, offset, flags);
                        return;
                    }
                    narrowed.append({ entry.first, quint32(entry.second) });
                }
                nativeFlush32(store, damage, target, offset, narrowed);
            },
            false);
}

namespace {
void applyTextPolicy(QWidget *widget)
{
    if (qobject_cast<QPushButton *>(widget))
        widget->setFocusPolicy(Qt::NoFocus);
    for (int attribute = 129; attribute <= 141; ++attribute)
        widget->setAttribute(static_cast<Qt::WidgetAttribute>(attribute), false);
    widget->setAttribute(Qt::WA_KoboEpdWfModeAutomatic);
    widget->setAttribute(Qt::WA_KoboEpdUpdateModeHeuristic);
}

void applyPagePolicy(QWidget *widget, bool clean)
{
    const bool dark = ui::WidgetTheme::locallyDark(platform::readerRoot(widget));
    // Keep the full native policy even when the widget exposes only low flags.
    pageWidget = widget;
    pagePolicy = clean ? repairPolicy(dark) : ordinaryPolicy(dark);
    for (int attribute = 129; attribute <= 141; ++attribute)
        widget->setAttribute(
                static_cast<Qt::WidgetAttribute>(attribute),
                bool((clean ? (dark ? gck16 : gc16) | full : pagePolicy) & bit(attribute)));
}
} // namespace

void prepareImagePaint(QWidget *widget, QPainter &painter, ImageSurface image)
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
    // Both MediaTek panel types support ordered dithering. Among i.MX
    // controllers only SLL does. The Nia (ULL) uses Kobo's painter instead.
    if (backend == RefreshBackend::Mtk
        || (backend == RefreshBackend::Imx && qgetenv("PLATFORM") == "mx6sll-ntx")) {
        paintedImage = widget;
        return;
    }
    // Keep CPU dithering out of the viewer's repeated pan and zoom paints.
    if (image == ImageSurface::ViewerGesture)
        return;
    const auto product = qgetenv("PRODUCT");
    if (backend == RefreshBackend::Imx || product == "europa" || product == "cadmus") {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setRenderHint(QPainter::Dithering);
    }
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
kobalt_reader_flush(QBackingStore *store, const QRegion &region, QWindow *target,
                    const QPoint &offset, const kobalt::platform::FlushFlags &flags)
{
    kobalt::DiagnosticOperation operation("display-flush");
    kobalt::platform::flushReader(store, region, target, offset, flags);
}

extern "C" __attribute__((visibility("default"))) void
kobalt_reader_flush32(QBackingStore *store, const QRegion &region, QWindow *target,
                      const QPoint &offset, const kobalt::platform::FlushFlags32 &flags)
{
    kobalt::DiagnosticOperation operation("display-flush");
    kobalt::platform::flushReader32(store, region, target, offset, flags);
}
