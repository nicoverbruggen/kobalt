#include "page_animation.h"
#include "framebuffer_driver.h"
#include "model/page_turn_animation.h"
#include "support/diagnostics.h"
#include "support/reading_density.h"
#include <algorithm>
#include <array>
#include <vector>
#include <cerrno>
#include <cstring>
#include <thread>
#if defined(__linux__) && defined(KOBALT_READER_HARDWARE)
#  include <sys/syscall.h>
#  include <sys/uio.h>
#endif

namespace kobalt {
PageAnimation::Ioctl nextAnimationIoctl = nullptr;
thread_local QSize pendingRotationSize;

namespace {
thread_local PageAnimation animation;

constexpr uint32_t skipColorFilter = 0x8000;

// Nickel can combine several flushes and then split the damage again. Adjust
// the rectangles that actually reach the driver, including deferred updates.
int submitDisplayUpdate(int fd, unsigned long request, void *argument)
{
    const auto send = nextAnimationIoctl;
    if (!argument || (request != PageAnimation::send && request != PageAnimation::sendImx))
        return send(fd, request, argument);

    const bool imx = request == PageAnimation::sendImx;
    std::array<uint32_t, 18> update{};
    const size_t bytes = imx ? 72 : 36;
    std::memcpy(update.data(), argument, bytes);
    if (imx) {
        // An alternate source rectangle must keep its own size and coordinates.
        constexpr uint32_t alternateBuffer = 0x100;
        if (!update[9] || (update[8] & alternateBuffer)
            || !((update[0] | update[1] | update[2] | update[3]) & 7))
            return send(fd, request, argument);
    } else if ((update[7] & skipColorFilter) || pageAnimationPanel() != AnimationPanel::Color) {
        return send(fd, request, argument);
    }

    const QSize screen = refreshScreenSize(fd);
    if (screen.isEmpty())
        return send(fd, request, argument);
    const auto width = uint32_t(screen.width()), height = uint32_t(screen.height());
    auto &top = update[0], &left = update[1], &w = update[2], &h = update[3];
    if (left >= width || top >= height || !w || !h || w > width - left || h > height - top)
        return send(fd, request, argument);

    if (imx) {
        // The ditherer processes whole 8-pixel blocks.
        const auto right = std::min(width, (left + w + 7) & ~7u);
        const auto bottom = std::min(height, (top + h + 7) & ~7u);
        left &= ~7u;
        top &= ~7u;
        w = right - left;
        h = bottom - top;
    } else {
        // hwtcon gives the colour renderer an inclusive right edge, but the
        // renderer stops before that column.
        if (w == width - left)
            return send(fd, request, argument);
        ++w;
    }
    const int result = send(fd, request, update.data());
    // Rotation can invalidate the extra column. hwtcon returns -9 (EBADF)
    // for invalid parameters before it queues the update.
    if (!imx && result < 0 && (errno == EBADF || errno == EINVAL))
        return send(fd, request, argument);
    // mxcfb returns the selected waveform and marker in the request.
    if (imx && result == 0)
        std::memcpy(argument, update.data(), bytes);
    return result;
}
} // namespace

void PageAnimation::arm(int direction, const QRect &update, bool dark, bool vertical,
                        AnimationPanel panel, SweepMode mode)
{
    direction_ =
            panel == AnimationPanel::None || (panel == AnimationPanel::Imx && dark) ? 0 : direction;
    update_ = update;
    result_ = PageAnimationResult::None;
    dark_ = dark;
    vertical_ = vertical;
    panel_ = panel;
    mode_ = mode;
    armed_ = std::chrono::steady_clock::now();
}

PageAnimationSupport animationSupport(const QByteArray &driver, bool enabled, bool hookAvailable)
{
    if (!enabled || !hookAvailable)
        return PageAnimationSupport::Unavailable;
    if (mtkFramebuffer(driver))
        return PageAnimationSupport::Supported;
    if (imxFramebuffer(driver))
        return PageAnimationSupport::Uncertain;
    if (driver == "disp")
        return PageAnimationSupport::UncertainBothThemes;
    return PageAnimationSupport::Unavailable;
}

AnimationPanel animationPanel(const QByteArray &product, const QByteArray &driver)
{
    const auto support = animationSupport(driver, true, true);
    if (support == PageAnimationSupport::Unavailable)
        return AnimationPanel::None;
    if (driver == "disp")
        return AnimationPanel::Allwinner;
    if (imxFramebuffer(driver))
        return AnimationPanel::Imx;
    if (support == PageAnimationSupport::Supported
        && (product.startsWith("monza")
            || (product.startsWith("spa") && product.contains("Colour"))))
        return AnimationPanel::Color;
    return AnimationPanel::Mono;
}

bool strongPageTurnRefreshSupported()
{
    const auto panel = pageAnimationPanel();
    return nextAnimationIoctl && panel != AnimationPanel::None
            && panel != AnimationPanel::Allwinner;
}

bool pageAnimationsAvailable()
{
    return pageAnimationsAvailable(pageAnimationSupport());
}

void armPageAnimation(int direction, const QRect &update, bool dark, SweepMode mode, bool vertical)
{
    if (pageAnimationsAvailable())
        animation.arm(direction, update, dark, vertical, pageAnimationPanel(), mode);
    else
        animation.cancel();
}

void cancelPageAnimation()
{
    animation.cancel();
}

PageAnimationResult pageAnimationResult()
{
    return animation.result();
}

bool pageAnimationSucceeded()
{
    return pageAnimationResult() == PageAnimationResult::Swept;
}

void beginPageRepair()
{
    animation.beginRepair();
}

bool endPageRepair()
{
    return animation.endRepair(nextAnimationIoctl);
}

void PageAnimation::beginRepair()
{
    repairing_ = true;
    repairFailed_ = repairSent_ = false;
    repairFd_ = -1;
    repairMarker_ = 0;
}

bool PageAnimation::endRepair(Ioctl next)
{
    const bool sent = repairSent_, failed = repairFailed_;
    const int fd = repairFd_;
    const uint32_t marker = repairMarker_;
    repairing_ = repairFailed_ = repairSent_ = false;
    if (!sent || !next)
        return false;
    uint32_t completion[2] = { marker, 0 };
    return next(fd, waitComplete, completion) >= 0 && !failed;
}

namespace {
// NickelDissolve targets 0.687 inches per band on Allwinner because every
// band waits for a full frame. Use Kobalt's panel density and the page width
// in the current orientation, not the longer edge of the panel.
int dispBandCount(int width)
{
    if (width < 512)
        return 10;
    constexpr int bandMils = 687;
    const int widthMils = int(qint64(width) * 1000 / readingPpi.load());
    return qBound(2, (widthMils + bandMils / 2) / bandMils, 12);
}

// DISP_EINK_UPDATE2 carries no size and its rectangle is indirect. Let the
// kernel validate both reads before using them to replace a firmware update.
bool copyDisp(void *out, const void *source, size_t size)
{
    if (!source)
        return false;
#if defined(__linux__) && defined(KOBALT_READER_HARDWARE)
    iovec local{ out, size }, remote{ const_cast<void *>(source), size };
    const int saved = errno;
    const auto copied = syscall(SYS_process_vm_readv, getpid(), &local, 1UL, &remote, 1UL, 0UL);
    errno = saved;
    return copied == long(size);
#else
    // Native tests and Pewter own both buffers. QEMU lacks process_vm_readv.
    std::memcpy(out, source, size);
    return true;
#endif
}
} // namespace

int PageAnimation::submitDisp(Ioctl next, int fd, void *argument, int direction)
{
    // The 32-bit disp2 driver copies seven words for both operations. Keep
    // Nickel's layers, frame result and rotation pointers on every submission.
    std::array<uintptr_t, 7> words{};
    std::array<int32_t, 4> area{};
    constexpr uintptr_t light = 0x80440, dark = 0x494, regionalGl16 = 0x420;
    const bool valid = copyDisp(words.data(), argument, sizeof(words))
            && copyDisp(area.data(), reinterpret_cast<void *>(words[0]), sizeof(area));
    const char *reason = !valid                  ? "invalid"
            : words[2] != (dark_ ? dark : light) ? "policy"
            : area[0] != update_.left() || area[1] != update_.top() || area[2] != update_.right()
                    || area[3] != update_.bottom()
            ? "rectangle"
            : update_.width() < 128 || update_.height() < 128                            ? "size"
            : std::chrono::steady_clock::now() - armed_ > std::chrono::milliseconds(500) ? "expired"
                                                                                         : nullptr;
    if (reason) {
        if (diagnosticsActive())
            diagnostic("page-animation", { { "result", reason }, { "mode", int(words[2]) } },
                       false);
        return next(fd, sendDisp, argument);
    }

    // Each frame must reach the controller before the next one is submitted.
    // Disp uses inclusive endpoints and eight-pixel alignment for the
    // interior boundaries. The outer edges must still cover the whole page.
    const int axis = vertical_ ? 1 : 0;
    const int origin = area[axis], length = vertical_ ? update_.height() : update_.width();
    const int bands = dispBandCount(length);
    const auto edge = [=](int i) {
        return origin + (i == bands ? length : (length * i / bands) & ~7);
    };
    words[0] = reinterpret_cast<uintptr_t>(area.data());
    words[2] = regionalGl16;
    using Clock = std::chrono::steady_clock;
    auto sends = Clock::duration::zero(), waits = Clock::duration::zero();
    int frame = -1;
    for (int i = 0; i < bands; ++i) {
        const int column = direction > 0 ? bands - i - 1 : i;
        area[axis] = edge(column);
        area[axis + 2] = edge(column + 1) - 1;
        const auto start = Clock::now();
        frame = next(fd, sendDisp, words.data());
        const auto sent = Clock::now();
        sends += sent - start;
        std::array<uintptr_t, 7> sync{ uintptr_t(frame) };
        if (frame < 0 || next(fd, waitDisp, sync.data()) < 0) {
            result_ = PageAnimationResult::Fallback;
            diagnostic("page-animation",
                       { { "result", "fallback" }, { "band", i }, { "failed", errno } },
                       DiagnosticSeverity::Warning);
            return next(fd, sendDisp, argument);
        }
        waits += Clock::now() - sent;
    }
    result_ = PageAnimationResult::Swept;
    if (diagnosticsActive())
        diagnostic("page-animation",
                   { { "result", "swept" },
                     { "bands", bands },
                     { "waveform", int(regionalGl16) },
                     { "full", false },
                     { "send_ms", std::chrono::duration<double, std::milli>(sends).count() },
                     { "wait_ms", std::chrono::duration<double, std::milli>(waits).count() } },
                   false);
    return frame;
}

int PageAnimation::submit(Ioctl next, int fd, unsigned long request, void *argument)
{
    if (!next) {
        errno = ENOSYS;
        return -1;
    }
    if (repairing_ && (request == send || request == sendImx)) {
        const int result = next(fd, request, argument);
        if (result < 0 || !argument)
            repairFailed_ = true;
        else {
            repairSent_ = true;
            repairFd_ = fd;
            // The driver writes the update marker in the seventh word.
            std::memcpy(&repairMarker_, static_cast<const char *>(argument) + 6 * sizeof(uint32_t),
                        sizeof(repairMarker_));
        }
        return result;
    }
    const bool imx = panel_ == AnimationPanel::Imx;
    const bool mono = panel_ != AnimationPanel::Color;
    const auto sendRequest = panel_ == AnimationPanel::Allwinner ? sendDisp : imx ? sendImx : send;
    if (request != sendRequest || !argument || !direction_)
        return next(fd, request, argument);
    const int direction = direction_;
    direction_ = 0;
    result_ = PageAnimationResult::Passthrough;
    if (request == sendDisp)
        return submitDisp(next, fd, argument, direction);
    std::array<uint32_t, 18> original{};
    const size_t bytes = imx ? 72 : 36;
    std::memcpy(original.data(), argument, bytes);
    const QRect submitted{ int(original[1]), int(original[0]), int(original[2]), int(original[3]) };
    // This request must belong to the completed page-turn flush. Never sweep
    // a clean/color update, another rectangle, or a later frame.
    // Each armed turn logs why it did or did not animate.
    const bool imxReading = imx && original[5] == uint32_t(mode_)
            && (original[4] == 5 || original[4] == 6 || original[4] == 7 || original[4] == 10);
    const bool nativeLight = !imx && !dark_ && original[4] == 4 && original[5] == 1;
    const bool nativeDark = !imx && dark_ && original[4] == 9 && original[5] == 1;
    const char *refused = std::chrono::steady_clock::now() - armed_ > std::chrono::milliseconds(500)
            ? "expired"
            : submitted != update_                            ? "rectangle"
            : !nativeLight && !nativeDark && !imxReading      ? "policy"
            : update_.width() < 128 || update_.height() < 128 ? "size"
                                                              : nullptr;
    if (refused) {
        // Per-turn details belong to detailed diagnostics only.
        if (diagnosticsActive())
            diagnostic("page-animation",
                       { { "result", refused }, { "waveform", int(original[4]) } }, false);
        return next(fd, request, argument);
    }
    std::vector<QRect> parts;
    // Start the sweep immediately. A separate header/footer submission would
    // make the body wait for those updates before its first band can begin.
    const int length = vertical_ ? update_.height() : update_.width();
    const int count = pageTurn::sweepBandCount(submitted.size());
    // On mxcfb, NickelDissolve leaves the remainder at the right edge,
    // even when that band is submitted first.
    // Align shared edges in framebuffer coordinates. The driver hook rounds
    // the outer edges, so adjacent dithered bands never share a block.
    const bool dithered = imx && original[9];
    const int origin = vertical_ ? update_.top() : update_.left();
    const auto edge = [&](int column) {
        if (!imx || column == 0 || column == count)
            return length * column / count;
        const int start = (length / count) * column;
        return dithered ? ((origin + start) & ~7) - origin : start;
    };
    for (int i = 0; i < count; ++i) {
        const int column = direction > 0 ? count - 1 - i : i;
        const int start = edge(column), end = edge(column + 1);
        const QRect band = vertical_
                ? QRect(update_.left(), update_.top() + start, update_.width(), end - start)
                : QRect(update_.left() + start, update_.top(), end - start, update_.height());
        parts.push_back(band);
    }
    int failed = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto &rect = parts[i];
        auto band = original;
        band[0] = uint32_t(rect.top());
        band[1] = uint32_t(rect.left());
        band[2] = uint32_t(rect.width());
        band[3] = uint32_t(rect.height());
        // Keep Nickel's reading waveform. Strength only changes the update mode.
        band[5] = uint32_t(mode_);
        if (!imx && !mono)
            band[7] |= skipColorFilter; // Text only.
        const bool last = i + 1 == parts.size();
        band[6] = last ? original[6] : marker_++;
        if (next(fd, sendRequest, band.data()) < 0 || (!imx && next(fd, wait, &band[6]) < 0)) {
            failed = errno ? errno : EIO;
            break;
        }
        // mxcfb has no submission wait. Use NickelDissolve's default pacing.
        if (imx && !last)
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    if (failed) {
        result_ = PageAnimationResult::Fallback;
        // A failed sweep may have painted some bands. Repaint the full area.
        if (next(fd, sendRequest, argument) >= 0) {
            uint32_t completion[2] = { original[6], 0 };
            next(fd, waitComplete, completion);
        }
        diagnostic("page-animation",
                   { { "result", "fallback" },
                     { "bands", int(parts.size()) },
                     { "failed", failed },
                     { "mono", mono } },
                   DiagnosticSeverity::Warning);
        errno = failed;
        return -1;
    }
    // Both strengths return after submission so the reader can accept input
    // while the last band settles.
    result_ = PageAnimationResult::Swept;
    if (diagnosticsActive())
        diagnostic("page-animation",
                   { { "result", "swept" },
                     { "bands", int(parts.size()) },
                     { "mono", mono },
                     { "waveform", int(original[4]) },
                     { "full", mode_ == SweepMode::Full } },
                   false);
    return 0;
}

int submitPageAnimation(int fd, unsigned long request, void *argument)
{
    // libkobo sends the empty framebuffer directly during a rotation, before
    // Qt can paint it. Skip just that full automatic update on mxcfb v2.
    if (request == PageAnimation::sendImx && argument && !pendingRotationSize.isEmpty()) {
        const auto size = pendingRotationSize;
        pendingRotationSize = {};
        std::array<uint32_t, 6> update{};
        std::memcpy(update.data(), argument, sizeof(update));
        constexpr uint32_t automatic = 257, full = 1;
        if (!update[0] && !update[1] && update[2] == uint32_t(size.width())
            && update[3] == uint32_t(size.height()) && update[4] == automatic
            && update[5] == full) {
            diagnostic("rotation-blank-skipped", {}, false);
            return 0;
        }
    }
    return animation.submit(nextAnimationIoctl ? submitDisplayUpdate : nullptr, fd, request,
                            argument);
}
} // namespace kobalt

extern "C" __attribute__((visibility("default"))) int
kobalt_animation_ioctl(int fd, unsigned long request, void *argument)
{
    return kobalt::submitPageAnimation(fd, request, argument);
}
