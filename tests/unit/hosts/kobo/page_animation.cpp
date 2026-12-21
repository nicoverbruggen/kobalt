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
    return animationPanel("", driver);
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
                    if (imx) {
                        require(data[4] == original[4], "mxcfb reading waveform changed");
                        for (size_t i = 7; i < original.size(); ++i)
                            require(data[i] == original[i],
                                    "mxcfb flags or trailing structure fields changed");
                    } else
                        require(data[4] == (dark ? 9u : 8u),
                                "Existing MTK colour waveform changed");
                    if (bands == 10)
                        require(data[6] == original[6], "Final marker was not retained");
                }
                require(bands == 10 && coverage == QRegion(rect),
                        "Sweep does not cover exactly the page");
            }
    // Only the Clara Colour keeps the native light reading waveform
    // on Strong sweeps. Keep the colour filter bypass on every text band.
    const auto savedProduct = qgetenv("PRODUCT");
    for (const auto &product : { QByteArray("spaKoboColour"), QByteArray("monzaKobo") }) {
        qputenv("PRODUCT", product);
        for (auto mode : { SweepMode::Full, SweepMode::Partial })
            for (bool dark : { false, true }) {
                PageAnimation animation;
                std::array<uint32_t, 18> update{ 0, 0, 1072, 1448, dark ? 9u : 4u, 1, 456 };
                calls.clear();
                animation.arm(1, QRect(0, 0, 1072, 1448), dark, false, false, false, mode);
                animation.submit(submit, 1, PageAnimation::send, update.data());
                const bool glr = product == "spaKoboColour" && mode == SweepMode::Full;
                const auto expectedWaveform = dark ? 9u : (glr ? 4u : 8u);
                int bands = 0;
                for (const auto &call : calls) {
                    if (call.request != PageAnimation::send)
                        continue;
                    ++bands;
                    require(call.data[4] == expectedWaveform && call.data[5] == uint32_t(mode)
                                    && (call.data[7] & 0x8000),
                            "Wrong colour sweep waveform, update mode or filter flag");
                }
                require(bands == 10 && animation.result() == PageAnimationResult::Swept,
                        "Colour sweep did not complete all ten bands");
            }
    }
    qputenv("PRODUCT", savedProduct);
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
            for (const auto &call : calls)
                if (call.request == request)
                    require(call.data[5] == uint32_t(mode) && call.data[4] == update[4],
                            "Sweep changed mode or monochrome reading waveform");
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
    for (int failure : { 1, 4, 11 }) {
        PageAnimation animation;
        std::array<uint32_t, 18> update{ 0, 0, 1072, 1448, 6, 0, 123 };
        animation.arm(1, QRect(0, 0, 1072, 1448), false, false, true, true);
        calls.clear();
        failAt = failure;
        require(animation.submit(submit, 1, PageAnimation::sendImx, update.data()) < 0,
                "Failed mxcfb submission reported success");
        require(animation.result() == PageAnimationResult::Fallback,
                "Failed sweep did not request repair");
        require(calls[calls.size() - 2].request == PageAnimation::sendImx
                        && calls[calls.size() - 2].data == update,
                "Failed sweep did not resubmit the exact original rectangle");
    }
}
