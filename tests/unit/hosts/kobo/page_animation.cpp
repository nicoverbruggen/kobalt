#include "hosts/kobo/display/page_animation.h"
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
bool enabled = true;

struct Call
{
    unsigned long request;
    std::array<uint32_t, 18> data{};
};

std::vector<Call> calls;
int failAt = -1;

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
        require(animationPanel(product, "mxc_epdc_fb") == AnimationPanel::Mono,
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
                calls.clear();
                failAt = -1;
                animation.arm(direction, rect, dark, false, imx, imx);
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
    // On the Libra 2 the right edge gets the extra four pixels in both
    // directions. Nickel keeps the last marker for any later wait.
    for (int direction : { -1, 1 }) {
        PageAnimation animation;
        std::array<uint32_t, 18> update{ 0, 0, 1264, 1680, 6, 0, 456 };
        calls.clear();
        animation.arm(direction, QRect(0, 0, 1264, 1680), false, false, true, true);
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
    // A full-mode turn must not change the following Standard sweep.
    for (bool imx : { false, true }) {
        PageAnimation animation;
        const auto request = imx ? PageAnimation::sendImx : PageAnimation::send;
        for (auto mode : { SweepMode::Full, SweepMode::Partial }) {
            std::array<uint32_t, 18> update{
                0, 0, 1072, 1448, imx ? 6u : 4u, imx ? uint32_t(mode) : 1u, 456
            };
            calls.clear();
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false, true, imx, mode);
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
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false, true, true);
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
            animation.arm(1, QRect(0, 0, 1072, 1448), false, false, true, imx, mode);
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
