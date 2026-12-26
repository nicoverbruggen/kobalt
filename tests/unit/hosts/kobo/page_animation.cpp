#include "hosts/kobo/display/page_animation.h"
#include "support/reading_density.h"
#include "check.h"
#include <QCoreApplication>
#include <QRegion>
#include <array>
#include <cstring>
#include <vector>
#include <cerrno>

namespace {
QByteArray driver;
QByteArray panelProduct;
QSize displaySize;
bool enabled = true;

struct Call
{
    unsigned long request;
    std::array<uint32_t, 18> data{};
};

std::vector<Call> calls;
int failAt = -1;

using DispWords = std::array<uintptr_t, 7>;
using DispArea = std::array<int32_t, 4>;
std::vector<DispArea> areas;
std::vector<uintptr_t> frames;
DispWords *originalDisp = nullptr;
int failSend = 0, failWait = 0, ordinary = 0;

int submitDisp(int fd, unsigned long request, void *argument)
{
    using kobalt::PageAnimation;
    require(fd == 9, "Disp changed the display descriptor");
    const auto *words = static_cast<uintptr_t *>(argument);
    if (request == PageAnimation::waitDisp) {
        require(areas.size() == frames.size() + 1 && words[0] == 100 + areas.size(),
                "Disp did not synchronize the last submitted frame");
        for (int i = 1; i < 7; ++i)
            require(!words[i], "Unexpected frame-sync argument");
        frames.push_back(words[0]);
        return int(frames.size()) == failWait ? -1 : 0;
    }
    require(request == PageAnimation::sendDisp, "Unexpected Disp request");
    if (argument == originalDisp) {
        ++ordinary;
        return 42;
    }
    require(areas.size() == frames.size() && words[2] == 0x420 && words[0] != (*originalDisp)[0],
            "Disp reused the original area, changed mode or missed a wait");
    for (int i : { 1, 3, 4, 5, 6 })
        require(words[i] == (*originalDisp)[i], "Disp changed an unrelated argument");
    DispArea area{};
    std::memcpy(area.data(), reinterpret_cast<void *>(words[0]), sizeof(area));
    areas.push_back(area);
    return int(areas.size()) == failSend ? -1 : 100 + int(areas.size());
}

void checkDisp()
{
    using namespace kobalt;
    driver = "disp";
    panelProduct = "europa";
    enabled = true;
    nextAnimationIoctl = submitDisp;
    require(pageAnimationSupport() == PageAnimationSupport::UncertainBothThemes
                    && pageAnimationPanel() == AnimationPanel::Allwinner
                    && !strongPageTurnRefreshSupported()
                    && animationSupport(driver, false, true) == PageAnimationSupport::Unavailable
                    && animationSupport(driver, true, false) == PageAnimationSupport::Unavailable,
            "Disp needs its own animation policy and a working hook");
    const int savedPpi = readingPpi.exchange(227);
    QRect page(3, 5, 1404, 1872);
    const DispArea original{ page.left(), page.top(), page.right(), page.bottom() };
    auto area = original;
    DispWords update{ uintptr_t(area.data()), 1, 0x80440, 3, 4, 5, 6 };
    originalDisp = &update;
    const auto turn = [&](int direction, bool dark) {
        areas.clear();
        frames.clear();
        ordinary = 0;
        armPageAnimation(direction, page, dark);
        const auto before = update;
        const int frame = kobalt_animation_ioctl(9, PageAnimation::sendDisp, update.data());
        require(update == before, "Disp overwrote the original arguments");
        return frame;
    };
    for (bool dark : { false, true })
        for (int direction : { 1, -1 }) {
            update[2] = dark ? 0x494 : 0x80440;
            require(turn(direction, dark) == 109 && pageAnimationSucceeded() && !ordinary
                            && frames.size() == 9 && area == original,
                    "Elipsa lost its final frame, rectangle or band count");
            int edge = direction > 0 ? page.right() + 1 : page.left();
            for (const auto &band : areas) {
                require(band[1] == page.top() && band[3] == page.bottom() && band[0] <= band[2]
                                && (band[0] - page.left()) % 8 == 0
                                && (direction > 0 ? band[2] + 1 : band[0]) == edge,
                        "Elipsa sweep has a gap, overlap or misaligned edge");
                edge = direction > 0 ? band[0] : band[2] + 1;
            }
            require(edge == (direction > 0 ? page.left() : page.right() + 1),
                    "Elipsa sweep missed the final edge");
            require(kobalt_animation_ioctl(9, PageAnimation::sendDisp, update.data()) == 42,
                    "A later update reused an armed sweep");
        }
    for (auto mode : { 0x4u, 0x80000004u, 0x80000090u, 0x80441u, 0x494u }) {
        update[2] = mode;
        require(turn(1, false) == 42 && areas.empty(), "Disp swept a flash or unknown mode");
    }
    update[2] = 0x80440;
    --area[2];
    require(turn(1, false) == 42 && areas.empty(), "Disp swept a different rectangle");
    area = original;
    page.setSize(QSize(1872, 1404));
    area = { page.left(), page.top(), page.right(), page.bottom() };
    require(turn(1, false) == 112 && frames.size() == 12,
            "Elipsa landscape sweep did not follow the wider page");
    readingPpi = 300;
    page.setSize(QSize(1440, 1920));
    area = { page.left(), page.top(), page.right(), page.bottom() };
    require(turn(1, false) == 107 && frames.size() == 7,
            "Sage sweep did not account for its higher panel density");
    readingPpi = savedPpi;
    for (bool wait : { false, true }) {
        failSend = wait ? 0 : 4;
        failWait = wait ? 4 : 0;
        require(turn(-1, false) == 42 && ordinary == 1 && areas.size() == 4
                        && pageAnimationResult() == PageAnimationResult::Fallback,
                "Disp left an incomplete page after a failed band");
    }
    cancelPageAnimation();
    originalDisp = nullptr;
}

int submit(int, unsigned long request, void *argument)
{
    Call call{ request, {} };
    const size_t bytes = request == kobalt::PageAnimation::sendImx ? 72
            : request == kobalt::PageAnimation::send               ? 36
                                                                   : 4;
    if (argument)
        std::memcpy(call.data.data(), argument, bytes);
    calls.push_back(call);
    if (int(calls.size()) == failAt) {
        errno = EIO;
        return -1;
    }
    return 0;
}
} // namespace

namespace kobalt {
QSize refreshScreenSize(int)
{
    return displaySize;
}

PageAnimationSupport pageAnimationSupport()
{
    return animationSupport(driver, enabled, nextAnimationIoctl != nullptr);
}

AnimationPanel pageAnimationPanel()
{
    return animationPanel(panelProduct, driver);
}
} // namespace kobalt

// Checks the page-animation support predicate and band submission for each Kobo display driver, with fake display calls.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace kobalt;
    checkDisp();
    for (const auto &backend :
         { QByteArray("hwtcon"), QByteArray("mxc_epdc_fb"), QByteArray("sunxi"), QByteArray() }) {
        driver = backend;
        for (bool built : { false, true })
            for (bool hook : { false, true }) {
                enabled = built;
                nextAnimationIoctl = hook ? submit : nullptr;
                const auto expected = !built || !hook ? PageAnimationSupport::Unavailable
                        : backend == "hwtcon"         ? PageAnimationSupport::Supported
                        : backend == "mxc_epdc_fb"    ? PageAnimationSupport::Uncertain
                                                      : PageAnimationSupport::Unavailable;
                require(strongPageTurnRefreshSupported()
                                == (hook && (backend == "hwtcon" || backend == "mxc_epdc_fb")),
                        "Strong needs a recognized display hook, independent of animation support");
                require(pageAnimationSupport() == expected,
                        "Backend, build flag or missing hook misclassified");
                require(pageAnimationsAvailable() == pageAnimationsAvailable(expected),
                        "Runtime and setting eligibility disagree");
                // Re-arm through both themes in one process to catch stale
                // light-mode state when dark mode becomes active.
                for (bool dark : { false, true, false }) {
                    const bool eligible = expected != PageAnimationSupport::Unavailable
                            && !(backend == "mxc_epdc_fb" && dark);
                    require(pageAnimationsEnabled(expected, dark) == eligible,
                            "Theme eligibility disagrees with the backend");
                    calls.clear();
                    armPageAnimation(1, QRect(0, 0, 1072, 1448), dark);
                    std::array<uint32_t, 18> update{ 0,
                                                     0,
                                                     1072,
                                                     1448,
                                                     backend == "hwtcon" ? (dark ? 9u : 4u)
                                                                         : (dark ? 10u : 6u),
                                                     backend == "hwtcon" ? 1u : 0u,
                                                     123 };
                    if (hook) {
                        kobalt_animation_ioctl(1,
                                               backend == "hwtcon" ? PageAnimation::send
                                                                   : PageAnimation::sendImx,
                                               update.data());
                        require((calls.size() > 1) == eligible,
                                "Ineligible backend or theme submitted a sweep");
                        if (!eligible)
                            require(calls.size() == 1 && calls[0].data == update,
                                    "Suppressed animation altered the ordinary update");
                    }
                }
                cancelPageAnimation();
            }
    }
    for (const auto *product : { "monza", "monzaTolino", "spaColour", "spaColourTolino" })
        require(animationPanel(product, "hwtcon") == AnimationPanel::Color,
                "Supported Kobo/Tolino colour panel lost");
    for (const auto *product : { "spaBW", "spaBWTolino", "goldfinch", "io", "cadmus", "unknown" }) {
        require(animationPanel(product, "hwtcon") == AnimationPanel::Mono,
                "MTK runtime policy depends on model list");
        require(animationPanel(product, "mxc_epdc_fb") == AnimationPanel::Imx,
                "i.MX mono panel misclassified");
        require(animationPanel(product, "sunxi") == AnimationPanel::None,
                "Unsupported backend accepted by model name");
    }
    // Exercise the real submission path. mxcfb copies 72 bytes, reuses the
    // reading waveform and never sends the hwtcon submission-wait request.
    for (bool imx : { false, true })
        for (bool dark : { false, true })
            for (int direction : { -1, 1 }) {
                PageAnimation animation;
                const QRect rect(3, 7, 1073, 1449);
                std::array<uint32_t, 18> original{ 7,
                                                   3,
                                                   1073,
                                                   1449,
                                                   imx ? (dark ? 10u : 6u) : (dark ? 9u : 4u),
                                                   imx ? 0u : 1u,
                                                   456,
                                                   0x1234 };
                for (size_t i = 8; i < original.size(); ++i)
                    original[i] = uint32_t(100 + i);
                original[9] = 0; // Test undithered bands at an arbitrary origin.
                calls.clear();
                failAt = -1;
                animation.arm(direction, rect, dark, false,
                              imx ? AnimationPanel::Imx : AnimationPanel::Color);
                require(animation.submit(submit, 1,
                                         imx ? PageAnimation::sendImx : PageAnimation::send,
                                         original.data())
                                == 0,
                        "Recognized reading update failed");
                if (imx && dark) {
                    require(calls.size() == 1 && calls[0].data == original,
                            "Direct i.MX dark-mode arm did not pass through unchanged");
                    require(animation.result() != PageAnimationResult::Swept,
                            "Direct i.MX dark-mode arm swept");
                    continue;
                }
                require(animation.result() == PageAnimationResult::Swept,
                        "Reading update did not sweep");
                QRegion coverage;
                int bands = 0, previous = direction > 0 ? rect.right() + 1 : rect.left() - 1;
                for (const auto &call : calls) {
                    require(!imx || call.request != PageAnimation::wait,
                            "mxcfb received an hwtcon wait");
                    if (call.request != (imx ? PageAnimation::sendImx : PageAnimation::send))
                        continue;
                    const auto &data = call.data;
                    const QRect band{ int(data[1]), int(data[0]), int(data[2]), int(data[3]) };
                    require((coverage & band).isEmpty(), "Sweep bands overlap");
                    require(direction > 0 ? band.left() < previous : band.left() > previous,
                            "Wrong sweep direction");
                    previous = band.left();
                    coverage += band;
                    ++bands;
                    require(data[5] == 0, "Sweep band is not partial");
                    require(data[4] == original[4], "Sweep changed the reading waveform");
                    if (imx) {
                        for (size_t i = 7; i < original.size(); ++i)
                            require(data[i] == original[i],
                                    "mxcfb flags or trailing structure fields changed");
                    }
                    if (bands == 10)
                        require(data[6] == original[6], "Final marker was not retained");
                }
                require(bands == 10 && coverage == QRegion(rect),
                        "Sweep does not cover exactly the page");
            }

    // Both colour panels keep the reading waveform and bypass the colour filter on text bands.
    struct Panel
    {
        const char *product;
        uint32_t width, height;
        int bands;
    };

    driver = "hwtcon";
    enabled = true;
    nextAnimationIoctl = submit;
    panelProduct = "spaKoboColour";
    // On the Clara Colour, even an aligned rectangle leaves its last column unchanged.
    for (const auto rect :
         { QRect(630, 146, 127, 85), QRect(536, 848, 128, 88), QRect(1070, 0, 1, 1),
           QRect(945, 0, 127, 85), QRect(0, 0, 1072, 1448) }) {
        for (const auto flags : { 0u, 1u, 0x8000u, 0x8001u }) {
            std::array<uint32_t, 9> update{ uint32_t(rect.y()),
                                            uint32_t(rect.x()),
                                            uint32_t(rect.width()),
                                            uint32_t(rect.height()),
                                            257,
                                            0,
                                            456,
                                            flags,
                                            flags & 1 ? 0x102u : 0u };
            const auto original = update;
            for (int width : { 0, 1072 }) {
                displaySize = QSize(width, 1448);
                calls.clear();
                kobalt_animation_ioctl(1, PageAnimation::send, update.data());
                auto expected = original;
                if (!(flags & 0x8000) && rect.right() + 1 < width)
                    ++expected[2];
                require(update == original && calls.size() == 1
                                && calls.front().request == PageAnimation::send
                                && !std::memcmp(calls.front().data.data(), expected.data(),
                                                sizeof(expected)),
                        "Colour conversion must cover the last changed pixel without crossing the screen edge");
            }
        }
    }
    // At the portrait boundary the extra column fits only in landscape.
    for (const auto *product : { "spaKoboColour", "spaTolinoColour", "monzaTolino" }) {
        panelProduct = product;
        std::array<uint32_t, 9> update{ 12, 944, 128, 88, 10, 1, 456, 0, 0 };
        displaySize = QSize(1448, 1072);
        calls.clear();
        kobalt_animation_ioctl(1, PageAnimation::send, update.data());
        require(calls.size() == 1 && calls.front().data[2] == 129,
                "Landscape colour update ignored the framebuffer width");
        displaySize.transpose();
        calls.clear();
        kobalt_animation_ioctl(1, PageAnimation::send, update.data());
        require(calls.size() == 1 && calls.front().data[2] == 128,
                "Portrait colour update exceeded the framebuffer width");
    }
    nextAnimationIoctl = [](int fd, unsigned long request, void *argument) {
        submit(fd, request, argument);
        if (calls.size() == 1) {
            errno = EBADF; // hwtcon rejected the padded rectangle.
            return -1;
        }
        return 0;
    };
    std::array<uint32_t, 9> rotated{ 12, 944, 128, 88, 10, 1, 456, 0, 0 };
    displaySize = QSize(1448, 1072);
    calls.clear();
    require(kobalt_animation_ioctl(1, PageAnimation::send, rotated.data()) == 0 && calls.size() == 2
                    && calls.front().data[2] == 129
                    && !std::memcmp(calls.back().data.data(), rotated.data(), sizeof(rotated)),
            "Rejected colour padding lost the original update");
    nextAnimationIoctl = submit;
    displaySize = {};
    for (const auto panel :
         { Panel{ "spaKoboColour", 1072, 1448, 10 }, Panel{ "monzaKobo", 1264, 1680, 12 } }) {
        panelProduct = panel.product;
        require(pageAnimationPanel() == AnimationPanel::Color, "Kobo colour panel misclassified");
        const QRect screen(0, 0, int(panel.width), int(panel.height));
        for (auto mode : { SweepMode::Full, SweepMode::Partial })
            for (bool dark : { false, true }) {
                const auto waveform = dark ? 9u : 4u;
                std::array<uint32_t, 18> update{
                    0, 0, panel.width, panel.height, waveform, 1, 456
                };
                calls.clear();
                armPageAnimation(1, screen, dark, mode);
                kobalt_animation_ioctl(1, PageAnimation::send, update.data());
                int bands = 0;
                for (const auto &call : calls) {
                    if (call.request != PageAnimation::send)
                        continue;
                    ++bands;
                    require(call.data[4] == waveform && call.data[5] == uint32_t(mode)
                                    && (call.data[7] & 0x8000),
                            "Wrong colour sweep waveform, update mode or filter flag");
                }
                require(bands == panel.bands && pageAnimationSucceeded()
                                && calls.size() == size_t(2 * bands)
                                && calls.back().request == PageAnimation::wait
                                && calls.back().data[0] == update[6],
                        "Colour sweep should return after the final submission wait");
            }
    }
    panelProduct = "spaKoboBW";
    displaySize = QSize(1072, 1448);
    std::array<uint32_t, 9> mono{ 146, 630, 127, 85, 257, 0, 456, 1, 0x102 };
    calls.clear();
    kobalt_animation_ioctl(1, PageAnimation::send, mono.data());
    require(calls.size() == 1 && calls.front().data[2] == 127, "Padded a monochrome update");

    // Nickel may combine adjacent picture and text flushes before splitting
    // them into a plain top strip and a dithered bottom strip.
    driver = "mxc_epdc_fb";
    panelProduct = "io";
    displaySize = QSize(1264, 1680);
    const auto imxUpdate = [&](QRect rect, uint32_t dither, QRect expected, uint32_t flags = 0) {
        std::array<uint32_t, 18> update{ uint32_t(rect.y()),
                                         uint32_t(rect.x()),
                                         uint32_t(rect.width()),
                                         uint32_t(rect.height()),
                                         257,
                                         0,
                                         123,
                                         0x1000,
                                         flags,
                                         dither,
                                         7 };
        auto wanted = update;
        wanted[0] = uint32_t(expected.y());
        wanted[1] = uint32_t(expected.x());
        wanted[2] = uint32_t(expected.width());
        wanted[3] = uint32_t(expected.height());
        calls.clear();
        require(kobalt_animation_ioctl(1, PageAnimation::sendImx, update.data()) == 0
                        && calls.size() == 1 && calls.front().data == wanted,
                "Incorrect i.MX request after the final damage split");
    };
    const QRect top(96, 96, 266, 44), bottom(96, 140, 208, 52);
    imxUpdate(top, 0, top);
    imxUpdate(bottom, 3, QRect(96, 136, 208, 56));
    const QRect battery(950, 66, 127, 85);
    for (uint32_t mode : { 1u, 2u, 3u })
        imxUpdate(battery, mode, QRect(944, 64, 136, 88));
    imxUpdate(QRect(174, 66, 127, 85), 3, QRect(168, 64, 136, 88));
    imxUpdate(QRect(980, 69, 81, 22), 3, QRect(976, 64, 88, 32));
    imxUpdate(QRect(9, 9, 1, 1), 3, QRect(8, 8, 8, 8));
    imxUpdate(QRect(1261, 1677, 3, 3), 3, QRect(1256, 1672, 8, 8));
    imxUpdate(battery, 0, battery);
    imxUpdate(battery, 3, battery, 0x100);
    // The driver can write its chosen waveform and marker back to Nickel.
    nextAnimationIoctl = [](int, unsigned long, void *argument) {
        auto *words = static_cast<uint32_t *>(argument);
        words[4] = 2;
        words[6] = 456;
        return 0;
    };
    std::array<uint32_t, 18> returned{ 66, 950, 127, 85, 257, 0, 123, 0x1000, 0, 3, 7 };
    kobalt_animation_ioctl(1, PageAnimation::sendImx, returned.data());
    require(returned[4] == 2 && returned[6] == 456, "Lost mxcfb results after rounding");
    nextAnimationIoctl = submit;
    displaySize = {};
    imxUpdate(battery, 3, battery);

    // On the Libra 2 the right edge gets the extra four pixels in both
    // directions. Nickel keeps the last marker for any later wait.
    for (int direction : { -1, 1 }) {
        PageAnimation animation;
        std::array<uint32_t, 18> update{ 0, 0, 1264, 1680, 6, 0, 456 };
        calls.clear();
        animation.arm(direction, QRect(0, 0, 1264, 1680), false, false, AnimationPanel::Imx);
        require(animation.submit(submit, 1, PageAnimation::sendImx, update.data()) == 0
                        && animation.result() == PageAnimationResult::Swept,
                "Libra 2 sweep failed");
        require(calls.size() == 12, "Standard mxcfb sweep should return after the last send");
        for (size_t i = 0; i < calls.size(); ++i) {
            const auto &call = calls[i];
            const auto column = direction > 0 ? 11 - i : i;
            require(call.request == PageAnimation::sendImx && call.data[1] == 105 * column
                            && call.data[2] == (column == 11 ? 109u : 105u),
                    "Wrong Libra 2 band boundaries");
            require((call.data[6] == update[6]) == (i == 11),
                    "Only the last submitted band should use Nickel's marker");
        }
    }
    // Exercise both the sweep and the final ioctl with an offset page.
    displaySize = QSize(1264, 1680);
    for (bool vertical : { false, true })
        for (int direction : { -1, 1 }) {
            std::array<uint32_t, 18> update{ 7, 3, 1258, 1668, 6, 0, 456, 0, 0, 3 };
            calls.clear();
            armPageAnimation(direction, QRect(3, 7, 1258, 1668), false, SweepMode::Partial,
                             vertical);
            require(kobalt_animation_ioctl(1, PageAnimation::sendImx, update.data()) == 0
                            && pageAnimationSucceeded() && calls.size() == 12,
                    "Dithered Libra 2 sweep failed");
            QRegion covered;
            for (const auto &call : calls) {
                const auto &data = call.data;
                const QRect band{ int(data[1]), int(data[0]), int(data[2]), int(data[3]) };
                require(!((data[0] | data[1] | data[2] | data[3]) & 7) && data[9] == 3,
                        "Dithered band split a block or lost its dithering");
                require((covered & band).isEmpty(), "Dithered bands overlap");
                covered += band;
            }
            require(covered == QRegion(QRect(QPoint(), displaySize)),
                    "Dithered bands missed part of the rounded page");
        }
    displaySize = {};
    // A full-mode turn must not change the following Standard sweep.
    for (bool imx : { false, true }) {
        PageAnimation animation;
        const auto request = imx ? PageAnimation::sendImx : PageAnimation::send;
        for (auto mode : { SweepMode::Full, SweepMode::Partial }) {
            std::array<uint32_t, 18> update{
                0, 0, 1072, 1448, imx ? 6u : 4u, imx ? uint32_t(mode) : 1u, 456
            };
            calls.clear();
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false,
                          imx ? AnimationPanel::Imx : AnimationPanel::Mono, mode);
            require(animation.submit(submit, 1, request, update.data()) == 0
                            && animation.result() == PageAnimationResult::Swept,
                    "An eligible text turn did not sweep");
            require(calls.size() == (imx ? 10u : 20u), "Unexpected sweep request count");
            for (size_t i = 0; i < calls.size(); i += imx ? 1 : 2) {
                const auto &call = calls[i];
                require(call.request == request && call.data[5] == uint32_t(mode)
                                && call.data[4] == update[4],
                        "Expected a band with the selected mode and reading waveform");
                if (!imx)
                    require(calls[i + 1].request == PageAnimation::wait
                                    && calls[i + 1].data[0] == call.data[6],
                            "MediaTek must wait only for submission of each band");
            }
        }
    }
    for (unsigned waveform : { 0u, 1u, 2u, 4u, 5u, 6u, 7u, 9u, 10u, 257u })
        for (unsigned mode : { 0u, 1u }) {
            PageAnimation animation;
            std::array<uint32_t, 18> update{ 0, 0, 1072, 1448, waveform, mode, 123 };
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false, AnimationPanel::Imx);
            calls.clear();
            animation.submit(submit, 1, PageAnimation::sendImx, update.data());
            const bool reading = mode == 0
                    && (waveform == 5 || waveform == 6 || waveform == 7 || waveform == 10);
            require((animation.result() == PageAnimationResult::Swept) == reading,
                    "mxcfb flash/menu/unknown waveform restrictions changed");
            if (!reading)
                require(calls.size() == 1 && calls[0].data == update,
                        "Rejected update did not pass through unchanged");
        }
    for (bool imx : { false, true })
        for (int failure : { 1, 4, imx ? 9 : 19, imx ? 10 : 20 }) {
            PageAnimation animation;
            const auto request = imx ? PageAnimation::sendImx : PageAnimation::send;
            const auto mode = failure == 4 ? SweepMode::Full : SweepMode::Partial;
            std::array<uint32_t, 18> update{
                0, 0, 1072, 1448, imx ? 6u : 4u, imx ? uint32_t(mode) : 1u, 123
            };
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false,
                          imx ? AnimationPanel::Imx : AnimationPanel::Mono, mode);
            calls.clear();
            failAt = failure;
            require(animation.submit(submit, 1, request, update.data()) < 0,
                    "Failed band submission reported success");
            require(animation.result() == PageAnimationResult::Fallback,
                    "Failed sweep did not request repair");
            require(calls.size() == size_t(failure + 2)
                            && calls[calls.size() - 2].request == request
                            && calls[calls.size() - 2].data == update
                            && calls.back().request == PageAnimation::waitComplete
                            && calls.back().data[0] == update[6],
                    "Failed sweep did not resubmit the exact original rectangle");
        }
}
