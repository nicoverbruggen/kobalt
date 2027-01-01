#include "hosts/kobo/nickel-qt5/refresh.h"
#include "platform/api/keyboard_state.h"
#include "ui/style/widget_theme.h"
#include "hosts/kobo/display/page_animation.h"
#include "hosts/kobo/display/refresh_overrides.h"
#include "hosts/kobo/display/sleep_refresh.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "ui/controls/widget_traits.h"
#include "support/diagnostics.h"
#include "check.h"
#include <QApplication>
#include <QBackingStore>
#include <QDialog>
#include <QElapsedTimer>
#include <QPaintEvent>
#include <QPainter>
#include <QImage>
#include <QKeyEvent>
#include <QTextEdit>
#include <array>
#include <cstring>
#include <vector>

namespace {
using Update = std::array<uint32_t, 18>;
std::vector<Update> updates, pendingPartial;
int flushes = 0;
// Every policy the adapter sent, in order.
std::vector<quint64> policies;
int expectImmediate = -1;
bool available = true;
bool mtkIoctl = false;
kobalt::AnimationPanel panel = kobalt::AnimationPanel::Imx;

int ioctl(int, unsigned long request, void *argument)
{
    if (request == kobalt::PageAnimation::sendDisp) {
        const auto *words = static_cast<uintptr_t *>(argument);
        const auto *rect = reinterpret_cast<const int32_t *>(words[0]);
        updates.push_back({ uint32_t(rect[1]), uint32_t(rect[0]), uint32_t(rect[2] - rect[0] + 1),
                            uint32_t(rect[3] - rect[1] + 1), uint32_t(words[2]) });
        return int(updates.size());
    }
    if (request == kobalt::PageAnimation::sendImx || request == kobalt::PageAnimation::send) {
        Update update{};
        std::memcpy(update.data(), argument,
                    request == kobalt::PageAnimation::send ? 36 : sizeof(update));
        updates.push_back(update);
    }
    return 0;
}

template <class Flags>
void flush(QBackingStore *, const QRegion &region, QWindow *, const QPoint &, const Flags &flags)
{
    ++flushes;
    for (const auto &entry : flags)
        policies.push_back(quint64(entry.second));
    for (const auto &entry : flags) {
        if (expectImmediate >= 0)
            require(bool(entry.second & 1) == bool(expectImmediate),
                    "Navigation submission lost its immediate flush flag or changed an unsplit call");
        const auto rect = entry.first;
        require(region.contains(rect), "Native flush policy lies outside submitted damage");
        if (panel == kobalt::AnimationPanel::Allwinner) {
            std::array<int32_t, 4> area{ rect.left(), rect.top(), rect.right(), rect.bottom() };
            const uintptr_t mode = (entry.second & (1U << 10)) ? 0x80440
                    : (entry.second & (1U << 13))              ? 0x494
                                                               : 0x4;
            std::array<uintptr_t, 7> words{ uintptr_t(area.data()), 1, mode };
            kobalt_animation_ioctl(1, kobalt::PageAnimation::sendDisp, words.data());
            continue;
        }
        Update update{ uint32_t(rect.top()),
                       uint32_t(rect.left()),
                       uint32_t(rect.width()),
                       uint32_t(rect.height()),
                       (entry.second & (1U << 13)) ? 10U : 6U,
                       (entry.second & (1U << 3)) ? 1U : 0U,
                       42 };
        if (mtkIoctl) {
            const quint64 gc16 = (quint64(1) << 37) | (quint64(1) << 6);
            update[4] = (quint64(entry.second) & gc16) ? 2U : 4U;
            if (update[5] == 0) {
                pendingPartial.push_back(update);
                continue;
            }
        }
        kobalt_animation_ioctl(
                1, mtkIoctl ? kobalt::PageAnimation::send : kobalt::PageAnimation::sendImx,
                update.data());
    }
}
} // namespace

namespace kobalt {
PageAnimationSupport pageAnimationSupport()
{
    if (panel == AnimationPanel::Allwinner)
        return PageAnimationSupport::UncertainBothThemes;
    if (mtkIoctl)
        return PageAnimationSupport::Supported;
    return available ? PageAnimationSupport::Uncertain : PageAnimationSupport::Unavailable;
}

AnimationPanel pageAnimationPanel()
{
    return panel;
}

QSize refreshScreenSize(int)
{
    return {};
}

void installPageAnimationHook() { }

bool diagnosticsActive()
{
    return false;
}

void diagnostic(const char *, QJsonObject, bool) { }

void diagnostic(const char *, QJsonObject, DiagnosticSeverity) { }

DiagnosticOperation::DiagnosticOperation(const char *name, std::function<bool()> stopped)
    : operation(name), interrupted(std::move(stopped))
{
}

DiagnosticOperation::~DiagnosticOperation() = default;
} // namespace kobalt

// Checks the Qt5 refresh adapter through both policy-list ABIs: i.MX text sweeps, coverage, full flashes and image exclusions.
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    using namespace kobalt;
    using namespace kobalt::platform;
    nextAnimationIoctl = ioctl;
    // Only the first full automatic i.MX update at the new size is the blank frame.
    {
        Update blank{ 0, 0, 400, 300, 257, 1, 42 };
        auto submit = [](Update update, unsigned long request = PageAnimation::sendImx) {
            require(kobalt_animation_ioctl(1, request, update.data()) == 0,
                    "Rotation update failed");
        };
        submit(blank);
        pendingRotationSize = QSize(400, 300);
        submit(blank, PageAnimation::send);
        submit({ 0, 0, 300, 400, 257, 1 });
        pendingRotationSize = QSize(400, 300);
        submit({ 0, 0, 400, 300, 257, 0 });
        pendingRotationSize = QSize(400, 300);
        submit({ 0, 0, 400, 300, 2, 1 });
        require(updates.size() == 5, "Rotation suppressed an unrelated update");
        pendingRotationSize = QSize(400, 300);
        submit(blank);
        require(updates.size() == 5, "Rotation displayed the blank framebuffer");
        submit(blank);
        require(updates.size() == 6, "Rotation suppressed a later frame");
        updates.clear();
    }
    nativeFlush = flush<FlushFlags>;
    nativeFlush32 = flush<FlushFlags32>;

    struct ReaderDialog final : QDialog, RefreshDriverOverride, ImxCapabilities
    {
        QRegion painted;

        void paintEvent(QPaintEvent *event) override
        {
            painted += event->region();
            QDialog::paintEvent(event);
        }
    } reader;

    reader.setModal(true);
    reader.resize(300, 400);
    reader.driver = "mxc_epdc_fb";
    reader.show();
    app.processEvents();
    {
        setReaderRefreshWindow(&reader);
        QWidget probe(&reader);
        for (bool supported : { false, true }) {
            reader.regal = reader.eclipse = supported;
            for (bool dark : { false, true }) {
                kobalt::ui::WidgetTheme::setDark(&reader, dark);
                requestRefresh(&probe, RefreshIntent::ReadingText);
                require(probe.testAttribute(Qt::WA_KoboEpdWfModeAutomatic) == !supported,
                        "Qt5 ignored an explicit i.MX waveform override");
            }
        }
    }
    QBackingStore store(reader.windowHandle());
    store.resize(reader.size());
    store.beginPaint(reader.rect());
    auto *pixels = static_cast<QImage *>(store.paintDevice());
    *pixels = QImage(reader.size(), QImage::Format_RGB32);
    pixels->fill(Qt::white);
    store.endPaint();
    for (const char *driver : { "hwtcon", "mxc_epdc_fb" }) {
        setReaderRefreshWindow(nullptr);
        QDialog opening(&reader);
        QApplication::setActiveWindow(&reader);
        const QRect row(10, 40, 280, 60);
        auto paint = [&](QRect rect, quint64 policy) {
            flushReader(&store, rect, reader.windowHandle(), {}, { { rect, policy } });
        };
        auto press = [&] {
            QElapsedTimer tap;
            tap.start();
            flushes = 0;
            flushReader(&store, row, reader.windowHandle(), {}, { { row, 1 }, { row, 0 } });
            require(flushes == 1, "Opening suppressed the press feedback");
            beginOpeningFeedback(&opening, tap);
            flushes = 0;
        };
        reader.driver = "unknown";
        press();
        paint(row, 0);
        require(flushes == 1, "Opening suppressed an unrecognized backend update");
        endOpeningFeedback(true);
        reader.driver = driver;
        press();
        paint(row, 0);
        require(!flushes, "Opening submitted the redundant row release");
        paint(row, 0);
        require(flushes == 1, "Opening suppressed a later update");
        reader.painted = {};
        endOpeningFeedback(false);
        app.processEvents();
        require(reader.painted.contains(row), "Cancellation left the book row highlighted");
        press();
        paint(row.translated(0, 60), 0);
        paint(row, 0);
        require(flushes == 2, "Unrelated damage did not disarm the row match");
        endOpeningFeedback(true);
        press();
        paint(row, 8);
        require(flushes == 1, "Opening suppressed a full refresh");
        endOpeningFeedback(true);
        press();
        flushReader(&store, row, reader.windowHandle(), {}, { { row, 0 }, { row, 8 } });
        require(flushes == 1, "Opening suppressed a mixed refresh");
        endOpeningFeedback(true);
        press();
        paint(row, 0);
        require(!flushes, "A later opening did not match its own row");
        reader.painted = {};
        endOpeningFeedback(true);
        app.processEvents();
        require(reader.painted.isEmpty(), "Presentation repainted the hidden book row");
        const QRect tile(10, 40, 65, 140);
        const quint64 home = 8388641; // Home cover on firmware 4.38 and 4.46
        auto paintTile = [&](quint64 policy) {
            if (policy == home)
                flushReader(&store, tile, reader.windowHandle(), {},
                            { { tile, home }, { tile, 0 } });
            else
                paint(tile, policy);
        };
        auto pressTile = [&](quint64 policy) {
            QElapsedTimer tap;
            tap.start();
            flushes = 0;
            paintTile(policy);
            require(flushes == 1, "Opening suppressed the cover press");
            beginOpeningFeedback(&opening, tap);
        };
        for (const auto policy : { quint64(1), home }) {
            pressTile(policy);
            paintTile(policy == home ? home : 0);
            require(flushes == 1, "Opening submitted the redundant cover release");
            reader.painted = {};
            endOpeningFeedback(false);
            app.processEvents();
            require(reader.painted.contains(tile), "Cancellation left the cover highlighted");
        }
        // Older firmware passes 32-bit flags. Exercise the two policies for
        // the same cover and the ordinary release of a My Books row or tile.
        for (const auto policy : { quint32(1), quint32(home) }) {
            const auto &area = policy == home ? tile : row;
            QElapsedTimer tap;
            tap.start();
            flushes = 0;
            flushReader32(&store, area, reader.windowHandle(), {},
                          { { area, policy }, { area, 0 } });
            require(flushes == 1, "Narrow flags lost the press");
            beginOpeningFeedback(&opening, tap);
            if (policy == home)
                flushReader32(&store, tile, reader.windowHandle(), {},
                              { { tile, policy }, { tile, 0 } });
            else
                flushReader32(&store, row, reader.windowHandle(), {}, { { row, 0 } });
            require(flushes == 1, "Narrow flags submitted the release");
            endOpeningFeedback(true);
        }
        pressTile(home);
        paintTile(home);
        require(flushes == 1, "Home refreshed the cover before the page");
        setReaderRefreshWindow(&reader);
        auto cleanup = [&] {
            policies.clear();
            requestScreenCleanup(&reader);
            paint(reader.rect(), 0);
            require(policies.size() == 1 && (policies.front() & 8), "Lost the page cleanup");
            return policies.front();
        };
        const auto firstPage = cleanup();
        endOpeningFeedback(true);
        const auto laterPage = cleanup();
        require(!(laterPage & 1) && firstPage == (laterPage | 1),
                "Only the first reading page should flush immediately");
        setReaderRefreshWindow(nullptr);
        pressTile(home);
        paint(tile, 0);
        require(flushes == 2, "Home suppressed an ordinary update");
        endOpeningFeedback(true);
        pressTile(1);
        paintTile(home);
        require(flushes == 2, "My Books suppressed a direct update");
        endOpeningFeedback(true);
        pressTile(1);
        flushReader(&store, tile, reader.windowHandle(), QPoint(1, 0), { { tile, 0 } });
        paint(tile, 0);
        require(flushes == 3, "An offset flush kept the cover match armed");
        endOpeningFeedback(true);
        pressTile(home);
        flushReader(&store, tile, reader.windowHandle(), {}, { { tile, home }, { tile, 8 } });
        require(flushes == 2, "Home suppressed an explicit refresh");
        endOpeningFeedback(true);
        pressTile(home);
        opening.setAttribute(Qt::WA_DontShowOnScreen);
        opening.show();
        paintTile(home);
        require(flushes == 2, "Visible loading screen suppressed a cover update");
        endOpeningFeedback(false);
        opening.hide();
        {
            QDialog logoDialog(&reader);
            logoDialog.resize(reader.size());
            logoDialog.setModal(true);
            logoDialog.show();
            QBackingStore logo(logoDialog.windowHandle());
            auto submit = [&](const QRect &area, bool narrow) {
                policies.clear();
                if (narrow)
                    flushReader32(&logo, area, logo.window(), {}, { { area, 8 } });
                else
                    flushReader(&logo, area, logo.window(), {}, { { area, 8 } });
                require(policies.size() == 1, "Opening lost a frame");
                return policies.front();
            };
            for (bool narrow : { false, true }) {
                logoDialog.setProperty("kobalt_opening_logo", true);
                require(submit(logoDialog.rect(), narrow) == ((1U << 5) | (1U << 2)),
                        "Light logo needs a direct partial refresh");
                require(submit(row, narrow) == 8, "Changed a partial Cancel repaint");
                logoDialog.setProperty("kobalt_revealing_reader", true);
                require(submit(logoDialog.rect(), narrow) == 8, "Changed the page reveal");
                logoDialog.setProperty("kobalt_revealing_reader", QVariant());
                logoDialog.setProperty("kobalt_opening_logo", QVariant());
                require(submit(logoDialog.rect(), narrow) == 8, "Changed the progress screen");
            }
            logoDialog.hide();
            app.processEvents();
        }
        QApplication::setActiveWindow(&reader);
        reader.driver = "mxc_epdc_fb";
        updates.clear();
        policies.clear();
    }
    const QRect damage(10, 20, 280, 360);
    for (bool legacy : { true, false })
        for (bool dark : { false, true }) {
            setReaderRefreshWindow(&reader);
            kobalt::ui::WidgetTheme::setDark(&reader, dark);
            const quint32 policy = (dark ? 1U << 13 : 1U << 10) | (1U << 2);
            auto submit = [&] {
                if (legacy)
                    flushReader32(&store, damage, reader.windowHandle(), {},
                                  { { damage, policy } });
                else
                    flushReader(&store, damage, reader.windowHandle(), {}, { { damage, policy } });
            };
            // Entering dark mode clears the screen before ordinary turns.
            pendingRotationSize = reader.size();
            submit();
            require(pendingRotationSize.isEmpty(), "Qt flush left a rotation clear pending");
            for (int direction : { -1, 1 }) {
                updates.clear();
                flushes = 0;
                setRefreshAnimation(&reader, direction);
                submit();
                require(flushes == 1 && updates.size() == (dark ? 1u : 10u),
                        "Qt5 i.MX must sweep only in light mode");
                require(bool(policies.back() & (1U << 23)) == !dark,
                        "Only animated i.MX turns should skip Nickel's completion wait");
                QRegion coverage;
                for (const auto &update : updates) {
                    require(update[4] == (dark ? 10U : 6U) && update[5] == 0,
                            "Sweep changed the i.MX reading waveform or partial mode");
                    coverage +=
                            QRect(int(update[1]), int(update[0]), int(update[2]), int(update[3]));
                }
                require(coverage == QRegion(dark ? damage : reader.rect()),
                        "Qt5 i.MX turn changed its expected update bounds");
                require(updates.back()[6] == 42, "Qt5 sweep lost the final update marker");
            }
            // On i.MX the ordinary waveform stays the same in both modes.
            for (int direction : { 0, 1 }) {
                updates.clear();
                policies.clear();
                setPageTurnHint(&reader, PageTurnRefresh::Strong);
                setRefreshAnimation(&reader, direction);
                submit();
                const auto expected = (policy & ~(1U << 2)) | (1U << 3) | 1U
                        | (direction && !dark ? 1U << 23 : 0U);
                require(policies.size() == 1 && policies.front() == expected
                                && updates.size() == (direction && !dark ? 10u : 1u),
                        "Strong ignored the i.MX animation setting or dark mode");
                QRegion coverage;
                for (const auto &update : updates) {
                    require(update[4] == (dark ? 10U : 6U) && update[5] == 1,
                            "Strong lost the i.MX reading waveform or full mode");
                    coverage +=
                            QRect(int(update[1]), int(update[0]), int(update[2]), int(update[3]));
                }
                require(coverage == QRegion(reader.rect()), "Strong left part of the page stale");
            }
            for (int excluded : { 0, 1, 2, 3 }) {
                updates.clear();
                flushes = 0;
                available = excluded != 0;
                setRefreshAnimation(&reader, excluded == 1 ? 0 : 1);
                if (excluded == 2) {
                    setPageTurnHint(&reader, PageTurnRefresh::Strong);
                    requestScreenCleanup(&reader);
                }
                auto content = pageRefreshContent(&reader);
                content.monoRepairs = excluded == 3 ? QRegion(damage) : QRegion();
                setPageRefreshContent(&reader, content);
                submit();
                require(flushes == 1 && updates.size() == 1,
                        "Excluded Qt5 update submitted animation bands");
                require(!(policies.back() & (1U << 23)),
                        "Excluded i.MX updates must keep their normal marker tracking");
                if (excluded == 2)
                    require(policies.back() == ((dark ? 1U << 12 : 1U << 6) | (1U << 3)),
                            "Strong replaced a scheduled i.MX cleanup");
            }
            available = true;
            auto content = pageRefreshContent(&reader);
            content.monoRepairs = {};
            setPageRefreshContent(&reader, content);
        }

    // Nickel adds a zero policy over the two separate parts of a slider edit.
    for (bool legacy : { true, false }) {
        setReaderRefreshWindow(&reader);
        ui::WidgetTheme::setDark(&reader, false);
        const QRect value(10, 20, 40, 30), slider(90, 25, 180, 20);
        const auto bounds = value.united(slider);
        const auto parts = QRegion(value) + slider;
        const quint32 automatic = (1U << 4) | (1U << 1);
        auto paint = [&](quint32 policy) {
            policies.clear();
            updates.clear();
            flushes = 0;
            if (legacy)
                flushReader32(&store, parts, store.window(), {},
                              { { value, automatic }, { slider, policy }, { bounds, 0 } });
            else
                flushReader(&store, parts, store.window(), {},
                            { { value, automatic }, { slider, policy }, { bounds, 0 } });
        };
        for (bool regal : { false, true }) {
            reader.regal = regal;
            paint(automatic);
            require(flushes == 1 && updates.size() == 1 && policies.size() == 1,
                    "i.MX split a slider and its value");
            const auto &u = updates.front();
            require(QRect(int(u[1]), int(u[0]), int(u[2]), int(u[3])) == bounds
                            && policies.front() == ((regal ? 1U << 10 : 1U << 4) | (1U << 2)),
                    "i.MX changed the slider bounds, text waveform or partial mode");
        }
        const quint32 cleanup = (1U << 6) | (1U << 3);
        paint(cleanup);
        require(policies.size() == 3 && policies[1] == cleanup,
                "i.MX merged an image cleanup into a slider edit");
    }

    // Disp requests a regional text waveform only for an armed page sweep.
    reader.driver = "disp";
    panel = AnimationPanel::Allwinner;
    for (bool legacy : { true, false })
        for (bool dark : { false, true }) {
            setReaderRefreshWindow(&reader);
            ui::WidgetTheme::setDark(&reader, dark);
            const quint32 automatic = (1U << 4) | (1U << 1);
            const auto paint = [&] {
                updates.clear();
                policies.clear();
                if (legacy)
                    flushReader32(&store, damage, reader.windowHandle(), {},
                                  { { damage, automatic } });
                else
                    flushReader(&store, damage, reader.windowHandle(), {},
                                { { damage, automatic } });
            };
            paint();
            paint();
            require(updates.size() == 1 && policies.front() == automatic,
                    "Disp changed an ordinary paint");
            setRefreshAnimation(&reader, 1);
            paint();
            const auto sweep = (dark ? 1U << 13 : 1U << 10) | (1U << 2) | (1U << 23) | 1U;
            require(policies.size() == 1 && policies.front() == sweep && updates.size() == 10
                            && updates.front()[4] == 0x420,
                    "Disp did not sweep a regional reading update");
            setRefreshAnimation(&reader, -1);
            requestScreenCleanup(&reader);
            paint();
            require(updates.size() == 1 && !(policies.front() & (1U << 23)),
                    "Disp replaced a scheduled flash");
        }
    panel = AnimationPanel::Mono;

    struct Navigation final : QWidget, ui::WidgetTraits
    {
        explicit Navigation(QWidget *parent) : QWidget(parent), WidgetTraits(this)
        {
            setNavigationBar(true);
        }
    } navigation(&reader);

    navigation.setGeometry(0, 340, 300, 60);
    navigation.show();
    reader.driver = "hwtcon";
    const QRect panelAndBar(0, 200, 300, 200);
    {
        setReaderRefreshWindow(&reader);
        kobalt::ui::WidgetTheme::setDark(&reader, false);
        QWidget preview(&reader);
        preview.setGeometry(10, 20, 200, 140);
        preview.show();
        QImage canvas(16, 16, QImage::Format_RGB32);
        QPainter painter(&canvas);
        const quint64 dither = 1U << 21;
        const quint64 automatic = (1U << 4) | (1U << 1);
        const auto paint = [&] {
            policies.clear();
            flushReader(&store, reader.rect(), reader.windowHandle(), {},
                        { { preview.geometry(), automatic }, { panelAndBar, automatic } });
            require(policies.size() == 1, "Sleep previews split one MTK paint");
            return policies.front();
        };
        const auto ordinary = paint();
        require(!(ordinary & dither), "Ordinary controls requested dithering");
        for (auto type : { AnimationPanel::Mono, AnimationPanel::Color }) {
            panel = type;
            prepareImagePaint(&preview, painter, ImageSurface::Preview);
            require(paint() == (ordinary | dither), "Merged sleep preview lost dithering");
            require(paint() == ordinary, "Dithering leaked to a later control paint");
            prepareImagePaint(&preview, painter, ImageSurface::ViewerGesture);
            require(paint() == (ordinary | dither), "Viewer gesture changed the MTK waveform");
            prepareImagePaint(&preview, painter, ImageSurface::ViewerGesture);
            prepareImagePaint(&preview, painter, ImageSurface::ViewerSettled);
            require(paint() == ordinary, "MTK dithered the settled viewer twice");
            prepareImagePaint(&preview, painter, ImageSurface::Illustration);
            require(paint() == (ordinary | dither), "Page illustration lost ordered dithering");
            require(paint() == ordinary, "Illustration dithering leaked to a text page");
        }
        panel = AnimationPanel::Mono;
        const auto platform = qgetenv("PLATFORM");
        const auto product = qgetenv("PRODUCT");
        const auto previewPolicy = [&](const char *board, const char *model, const char *driver,
                                       bool hardware, bool software) {
            qputenv("PLATFORM", board);
            qputenv("PRODUCT", model);
            reader.driver = driver;
            painter.save();
            prepareImagePaint(&preview, painter, ImageSurface::Preview);
            require(painter.testRenderHint(QPainter::Dithering) == software,
                    "Unexpected Qt5 software dithering policy");
            painter.restore();
            policies.clear();
            const auto area = preview.geometry();
            flushReader32(&store, area, reader.windowHandle(), {}, { { area, 4 } });
            require(policies.size() == 1 && bool(policies.front() & dither) == hardware,
                    "Wrong ordered dither bit in narrow Qt5 policy");
            policies.clear();
            prepareImagePaint(&preview, painter, ImageSurface::ViewerGesture);
            flushReader32(&store, area, reader.windowHandle(), {}, { { area, 4 } });
            require(!painter.testRenderHint(QPainter::Dithering) && policies.size() == 1
                            && bool(policies.front() & dither) == hardware,
                    "Panning should use hardware dithering only");
            policies.clear();
            prepareImagePaint(&preview, painter, ImageSurface::ViewerSettled);
            flushReader32(&store, area, reader.windowHandle(), {}, { { area, 4 } });
            require(!painter.testRenderHint(QPainter::Dithering) && policies.size() == 1
                            && !(policies.front() & dither),
                    "Qt5 dithered the settled viewer twice");
        };
        previewPolicy("mx6sll-ntx", "io", "mxc_epdc_fb", true, false);
        previewPolicy("mx6ull-ntx", "luna", "mxc_epdc_fb", false, true);
        previewPolicy("mx6sl-ntx", "star", "mxc_epdc_fb", false, true);
        previewPolicy("mx6sll-ntx", "star", "mxc_epdc_fb", true, false);
        previewPolicy("mx50-ntx", "phoenix", "mxc_epdc_fb", false, true);
        previewPolicy("", "cadmus", "disp", false, true);
        previewPolicy("", "europa", "disp", false, true);
        previewPolicy("", "unknown", "unknown", false, false);
        previewPolicy("mt8113t-ntx", "condor", "hwtcon", true, false);
        panel = AnimationPanel::Color;
        previewPolicy("mt8113t-ntx", "monza", "hwtcon", true, false);
        previewPolicy("mt8113t-ntx", "spaColour", "hwtcon", true, false);
        qputenv("PLATFORM", platform);
        qputenv("PRODUCT", product);
        QWidget power;
        power.setAttribute(Qt::WA_DontShowOnScreen);
        power.resize(reader.size());
        QWidget frame(&power);
        frame.setGeometry(power.rect());
        power.show();
        QBackingStore native(power.windowHandle());
        native.resize(power.size());
        SleepRefresh sleep;
        const auto cover = [&](AnimationPanel type, bool clean) {
            panel = type;
            sleep.begin(clean);
            prepareImagePaint(&frame, painter, ImageSurface::SleepFrame);
            sleep.painted(&frame);
            require(paint() == ordinary, "Sleep frame changed another window's policy");
            setSleepHandoff(&reader, true);
            policies.clear();
            flushReader(&native, power.rect(), power.windowHandle(), {}, { { power.rect(), 4 } });
            setSleepHandoff(&reader, false);
            const quint64 expected = clean ? (1U << 6) | (1U << 3) : 4;
            require(policies.size() == 1 && policies.front() == (expected | dither),
                    "Sleep cover lost dithering or changed the cleanup waveform");
            policies.clear();
            flushReader(&native, damage, power.windowHandle(), {}, { { damage, 4 } });
            require(policies.size() == 1 && policies.front() == 4,
                    "Sleep status update repeated the cover policy");
        };
        for (bool clean : { false, true }) {
            cover(AnimationPanel::Color, clean);
            cover(AnimationPanel::Mono, clean);
        }
        updates.clear();
        policies.clear();
    }
    for (bool legacy : { true, false }) {
        setReaderRefreshWindow(&reader);
        kobalt::ui::WidgetTheme::setDark(&reader, false);
        const quint64 policy = (legacy ? quint64(1) << 10 : quint64(1) << 38) | (1U << 3);
        auto submit = [&] {
            if (legacy)
                flushReader32(&store, panelAndBar, reader.windowHandle(), {},
                              { { panelAndBar, quint32(policy) } });
            else
                flushReader(&store, panelAndBar, reader.windowHandle(), {},
                            { { panelAndBar, policy } });
        };
        updates.clear();
        flushes = 0;
        expectImmediate = 1;
        submit();
        // One paint is one screen update: the panel and the tabs together, in
        // partial mode, so unchanged tab pixels are not driven.
        require(flushes == 1 && updates.size() == 1,
                "MTK split one paint of a panel and its tabs into several updates");
        {
            const auto &update = updates[0];
            const QRect rect{ int(update[1]), int(update[0]), int(update[2]), int(update[3]) };
            require(rect == panelAndBar, "MTK's one update lost painted pixels");
            require(update[5] == 0U, "MTK drove unchanged tab pixels in full mode");
        }
        // Opening the bars over a picture leaves the picture alone.
        setPageRefreshContent(&reader, { damage, damage, true });
        setControlsOpening(&reader, true);
        setPlainControls(&reader, true);
        updates.clear();
        flushes = 0;
        expectImmediate = 0;
        submit();
        require(flushes == 1 && updates.size() == 1 && updates[0][5] == 0
                        && updates[0][2] == unsigned(reader.width())
                        && updates[0][3] == unsigned(reader.height()),
                "Opening the bars over an illustration must use one partial screen update");
        require(!controlsRefresh(&reader).opening, "The opening hint survived the first flush");
        setPlainControls(&reader, false);
        setPageRefreshContent(&reader, {});
        expectImmediate = 1;
        for (bool plain : { true, false }) {
            setNavigationDismissal(&reader, true);
            setNavigationDismissalPlain(&reader, plain);
            updates.clear();
            flushes = 0;
            submit();
            require(flushes == 1 && updates.size() == 1,
                    "Panel dismissal and tab deselection were submitted separately");
            require(updates[0][5] == (plain ? 0U : 1U),
                    "Dismissal did not preserve text-only versus image cleanup mode");
            require(!controlsRefresh(&reader).navigationDismissal,
                    "Navigation dismissal was not consumed");
            updates.clear();
            flushes = 0;
            submit();
            require(flushes == 1 && updates.size() == 1 && updates[0][5] == 0U,
                    "An unrelated paint reused the navigation dismissal transaction");
        }
        QWidget overlay(&reader);
        overlay.setGeometry(navigation.geometry());
        overlay.show();
        overlay.raise();
        expectImmediate = 0;
        updates.clear();
        submit();
        require(updates.size() == 1 && updates[0][5] == 1,
                "An overlay inherited the navigation partial refresh");
        overlay.hide();
        navigation.hide();
        updates.clear();
        submit();
        require(updates.size() == 1 && updates[0][5] == 1,
                "Hidden navigation changed the refresh policy");
        for (const bool plain : { true, false }) {
            setPlainControls(&reader, plain);
            setControlsOpening(&reader, true);
            updates.clear();
            submit();
            require(updates.size() == 1 && updates[0][5] == (plain ? 0U : 1U),
                    "Opening controls did not preserve the page refresh mode");
            const auto &update = updates[0];
            const QRect bounds{ int(update[1]), int(update[0]), int(update[2]), int(update[3]) };
            require(bounds == reader.rect() && !controlsRefresh(&reader).opening,
                    "Opening controls did not consume one whole-screen update");
        }
        setPartialControls(&reader, reader.rect());
        updates.clear();
        submit();
        require(updates.size() == 1 && updates[0][5] == 0,
                "An edit inside the panel lost its partial refresh");
        setPartialControls(&reader, panelAndBar);
        updates.clear();
        submit();
        require(updates.size() == 1 && updates[0][5] == 1,
                "Showing an entire panel inherited partial mode from a smaller edit");
        setPartialControls(&reader, {});
        navigation.show();
        setNavigationDismissal(&reader, true);
        setNavigationDismissalPlain(&reader, true);
        requestScreenCleanup(&reader);
        updates.clear();
        submit();
        require(updates.size() == 1 && updates[0][5] == 1,
                "Navigation split an explicit full cleanup");
    }
    for (bool legacy : { true, false }) {
        setReaderRefreshWindow(&reader);
        kobalt::ui::WidgetTheme::setDark(&reader, false);
        const QRect keyboard(0, 280, 300, 120), editor(20, 20, 250, 40), key(100, 300, 40, 40);
        kobalt::platform::setKeyboardBounds(&reader, keyboard);
        kobalt::platform::setKeyboardEditorBounds(&reader, editor);
        const quint64 policy = (legacy ? quint64(1) << 10 : quint64(1) << 38) | (1U << 3);
        const QRegion edits = QRegion(key) + editor;
        updates.clear();
        flushes = 0;
        expectImmediate = 0;
        if (legacy)
            flushReader32(&store, edits, reader.windowHandle(), {},
                          { { key, quint32(policy) }, { editor, quint32(policy) } });
        else
            flushReader(&store, edits, reader.windowHandle(), {},
                        { { key, policy }, { editor, policy } });
        require(flushes == 1 && updates.size() == 1 && updates[0][5] == 0,
                "Keyboard key and field must submit one partial update through both Qt5 ABIs");
        const auto bounds = edits.boundingRect();
        require(updates[0][0] == uint32_t(bounds.top()) && updates[0][1] == uint32_t(bounds.left())
                        && updates[0][2] == uint32_t(bounds.width())
                        && updates[0][3] == uint32_t(bounds.height()),
                "Keyboard edit update lost key or field damage");
    }
    for (bool legacy : { true, false }) {
        // A rounded mask cuts a paint into one rectangle per row, and their
        // policies can differ. MTK must still show the paint as one update.
        setReaderRefreshWindow(&reader);
        kobalt::ui::WidgetTheme::setDark(&reader, false);
        kobalt::platform::setKeyboardBounds(&reader, QRect());
        kobalt::platform::setKeyboardEditorBounds(&reader, QRect());
        const quint64 waveform = legacy ? quint64(1) << 10 : quint64(1) << 38;
        QRegion rows;
        FlushFlags wideFlags;
        QList<QPair<QRect, quint32>> narrowFlags;
        for (int row = 0; row < 12; ++row) {
            const QRect rect(20 + row % 3, 30 + row * 2, 120 - 2 * (row % 3), 1);
            const quint64 policy = waveform | (row % 2 ? 1U << 3 : 1U << 1);
            rows += rect;
            wideFlags.append({ rect, policy });
            narrowFlags.append({ rect, quint32(policy) });
        }
        updates.clear();
        flushes = 0;
        expectImmediate = -1;
        if (legacy)
            flushReader32(&store, rows, reader.windowHandle(), {}, narrowFlags);
        else
            flushReader(&store, rows, reader.windowHandle(), {}, wideFlags);
        require(flushes == 1 && updates.size() == 1,
                "MTK split one masked paint into an update per row");
        const auto bounds = rows.boundingRect();
        require(updates[0][0] == uint32_t(bounds.top()) && updates[0][1] == uint32_t(bounds.left())
                        && updates[0][2] == uint32_t(bounds.width())
                        && updates[0][3] == uint32_t(bounds.height()) && updates[0][5] == 0,
                "MTK's one update for a masked paint is not partial over its rows");
    }
    // A selection drag uses the direct waveform in partial mode. The flush
    // after it redraws the dragged area once with the text waveform.
    reader.driver = "mxc_epdc_fb";
    kobalt::ui::WidgetTheme::setDark(&reader, false);
    for (bool legacy : { true, false }) {
        setReaderRefreshWindow(&reader);
        const QRect step(40, 60, 80, 40), next(50, 200, 40, 20);
        const quint32 automaticPartial = (1U << 4) | (1U << 2);
        auto submit = [&](const QRect &rect) {
            if (legacy)
                flushReader32(&store, rect, reader.windowHandle(), {},
                              { { rect, automaticPartial } });
            else
                flushReader(&store, rect, reader.windowHandle(), {},
                            { { rect, automaticPartial } });
        };
        kobalt::platform::setAnnotationDragging(&reader, true);
        policies.clear();
        submit(step);
        require(policies.size() == 1 && policies[0] == ((1U << 5) | (1U << 2)),
                "A drag step did not use the direct waveform in partial mode");
        kobalt::platform::setAnnotationDragging(&reader, false);
        policies.clear();
        submit(next);
        require(policies.size() == 2 && policies[0] == ((1U << 10) | (1U << 3)),
                "The flush after a drag did not redraw it with REAGL in full mode");
        policies.clear();
        submit(next);
        require(policies.size() == 1, "The drag cleanup repeated");
    }
    panel = AnimationPanel::Color;
    navigation.hide();
    reader.driver = "hwtcon";
    kobalt::ui::WidgetTheme::setDark(&reader, false);
    for (const bool legacy : { true, false }) {
        setReaderRefreshWindow(&reader);
        QTextEdit note(&reader);
        {
            QTextEdit previous(&reader);
            kobalt::platform::setNoteEditor(&reader, &previous);
            kobalt::platform::setNoteEditor(&reader, &note);
        }
        require(kobalt::platform::noteEditor(&reader) == &note,
                "Deleting the old note detached its replacement");
        kobalt::platform::setNativeKeyboardEditor(&note, &note, true);
        note.setGeometry(20, 70, 250, 120);
        note.show();
        note.setFocus();
        app.processEvents();
        require(app.focusWidget() == &note, "The note text box must hold focus");
        const auto *viewport = note.viewport();
        const QPoint origin = viewport->mapTo(&reader, QPoint());
        const QRect typing(origin, QSize(140, 35));
        const QRect covered(origin + QPoint(20, 10), QSize(100, 18));
        const QRect exposed(55, 225, 140, 18);
        const QRect keyboard(0, 280, 300, 120);
        const QRect underKeyboard(45, 320, 130, 18);
        kobalt::platform::setKeyboardBounds(&reader, keyboard);
        setAnnotationRegions(&reader, QRegion(covered), QRegion(covered) + exposed);
        const quint64 text = quint64(1) << (legacy ? 10 : 38);
        const quint64 image = quint64(1) << (legacy ? 6 : 37);
        constexpr quint64 full = 1U << 3, partial = 1U << 2;
        const auto submit = [&](const QRect &bounds) {
            policies.clear();
            if (legacy)
                flushReader32(&store, bounds, reader.windowHandle(), {},
                              { { bounds, quint32(text | full) } });
            else
                flushReader(&store, bounds, reader.windowHandle(), {}, { { bounds, text | full } });
        };
        QKeyEvent key(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
        QApplication::sendEvent(&note, &key);
        require(note.toPlainText() == QStringLiteral("a"), "The key did not edit the note");
        submit(typing);
        require(policies == std::vector<quint64>{ text | partial },
                "Typing over a covered colour highlight did not use partial text refresh");
        // Qt can include the entire window in the damage from a keypress.
        const QRegion highlights = QRegion(covered) + underKeyboard + exposed;
        setAnnotationRegions(&reader, highlights, highlights);
        submit(reader.rect());
        require(policies == std::vector<quint64>{ image | full },
                "The first note paint did not repair the visible highlight");
        submit(reader.rect());
        require(policies == std::vector<quint64>{ text | full },
                "A key repaint requested another cleanup for the note background");
        require(annotationRefresh(&reader).annotationRepairs == QRegion(covered) + underKeyboard,
                "A key repaint consumed the covered highlight cleanup");
        setAnnotationRegions(&reader, highlights, highlights);
        submit(exposed);
        require(policies == std::vector<quint64>{ image | full },
                "Typing suppressed a pending repair for a changed highlight");
        // Done hides the keyboard and moves focus without closing the note.
        note.clearFocus();
        kobalt::platform::setNativeKeyboardEditor(&note, &note, false);
        kobalt::platform::setKeyboardBounds(&reader, QRect());
        submit(underKeyboard);
        require(policies == std::vector<quint64>{ image | full },
                "Closing the keyboard did not repair the highlight it exposed");
        setAnnotationRegions(&reader, highlights, QRegion(covered) + exposed);
        submit(typing);
        require(policies == std::vector<quint64>{ text | full },
                "Closing the keyboard requested image cleanup through the note");
        submit(typing.united(exposed));
        require(policies == std::vector<quint64>{ image | full },
                "The note suppressed cleanup of an exposed highlight");
        require(annotationRefresh(&reader).annotationRepairs == QRegion(covered),
                "A mixed refresh consumed the hidden highlight cleanup");
        note.hide();
        setAnnotationRegions(&reader, {}, {});
        submit(typing);
        require(policies == std::vector<quint64>{ image | full },
                "Dismissing the note did not repair the exposed page");
        require(annotationRefresh(&reader).annotationRepairs.isEmpty(),
                "The exposed highlight cleanup did not clear its pending damage");
    }
    require(!kobalt::platform::noteEditor(&reader), "The reader retained a deleted note field");
    // MediaTek sweeps use the selected mode only on eligible text turns.
    mtkIoctl = true;
    setReaderRefreshWindow(&reader);
    kobalt::ui::WidgetTheme::setDark(&reader, false);
    constexpr quint64 mtkText = quint64(1) << 38, fullMode = 1U << 3;
    auto submitTurn = [&](PageTurnRefresh strength, const QRegion &images, int direction = 0) {
        requestReadingRefresh(
                &reader,
                { RefreshIntent::ReadingPage, { images, images, false }, strength, direction });
        updates.clear();
        flushReader(&store, damage, reader.windowHandle(), {}, { { damage, mtkText | fullMode } });
        // The firmware can deliver a partial update after the adapter has returned.
        for (auto &update : pendingPartial)
            kobalt_animation_ioctl(1, PageAnimation::send, update.data());
        pendingPartial.clear();
        const bool sweep = direction && images.isEmpty();
        require(bool(policies.back() & (1U << 23)) == sweep,
                "Only MediaTek text sweeps should skip Nickel's marker waits");
        require(updates.size() == (sweep ? 10u : 1u), "Unexpected MediaTek sweep or update count");
        if (sweep)
            for (const auto &update : updates)
                require(update[5] == unsigned(strength == PageTurnRefresh::Strong),
                        "MediaTek sweep ignored the page turn strength");
        return updates.front();
    };
    for (bool illustrated : { false, true }) {
        const QRegion images = illustrated ? QRegion(damage) : QRegion();
        const auto standard = submitTurn(PageTurnRefresh::Standard, images);
        require(standard[4] == 4 && standard[5] == unsigned(illustrated),
                "Standard changed the page turn policy");
        const auto strong = submitTurn(PageTurnRefresh::Strong, images, illustrated ? 1 : 0);
        require(strong[0] == 0 && strong[1] == 0 && strong[2] == unsigned(reader.width())
                        && strong[3] == unsigned(reader.height()) && strong[4] == 4
                        && strong[5] == 1,
                "Strong did not use a whole-screen full-mode reading update");
    }
    submitTurn(PageTurnRefresh::Strong, {}, 1);
    submitTurn(PageTurnRefresh::Standard, {}, -1);
    const auto ui = submitTurn(PageTurnRefresh::None, {});
    require(ui[4] == 4, "Strong leaked into a later UI update");

    requestScreenCleanup(&reader);
    const auto clean = submitTurn(PageTurnRefresh::Strong, {});
    require(clean[4] == 2 && clean[5] == 1 && clean[2] == unsigned(reader.width())
                    && clean[3] == unsigned(reader.height()),
            "Strong changed the scheduled cleanup");

    std::puts("PASS: Qt5 refresh policy, sweep, drag and page turn strength checks");
}
