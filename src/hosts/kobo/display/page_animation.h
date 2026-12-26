#pragma once
#include "platform/api/page_animation_support.h"
#include <QByteArray>
#include <QSize>
#include <QRect>
#include <chrono>
#include <cstdint>

namespace kobalt {
bool strongPageTurnRefreshSupported();

// The display update mode applies to each rectangle of the sweep.
enum class SweepMode : uint32_t { Partial = 0, Full = 1 };
enum class PageAnimationResult { None, Passthrough, Swept, Fallback };
enum class AnimationPanel { None, Mono, Color, Imx, Allwinner };

// Band submission adapted from NickelDissolve (MIT; see its notice).
class PageAnimation
{
public:
    using Ioctl = int (*)(int, unsigned long, void *);
    static constexpr unsigned long send = 0x4024462e, wait = 0x40044637, waitComplete = 0xc008462f;
    static constexpr unsigned long sendImx = 0x4048462e;
    static constexpr unsigned long sendDisp = 0x406, waitDisp = 0x4014;
    void arm(int direction, const QRect &update, bool dark, bool vertical, AnimationPanel panel,
             SweepMode mode = SweepMode::Partial);

    void cancel()
    {
        direction_ = 0;
        result_ = PageAnimationResult::None;
    }

    int submit(Ioctl next, int fd, unsigned long request, void *argument);
    void beginRepair();
    bool endRepair(Ioctl next);

    // Read this after the armed flush. Cancel clears it before the next flush.
    PageAnimationResult result() const { return result_; }

private:
    int submitDisp(Ioctl next, int fd, void *argument, int direction);
    int direction_ = 0;
    PageAnimationResult result_ = PageAnimationResult::None;
    QRect update_;
    SweepMode mode_ = SweepMode::Partial;
    AnimationPanel panel_ = AnimationPanel::None;
    bool dark_ = false, vertical_ = false;
    std::chrono::steady_clock::time_point armed_;
    uint32_t marker_ = 0xe0000000;
    bool repairing_ = false, repairFailed_ = false, repairSent_ = false;
    int repairFd_ = -1;
    uint32_t repairMarker_ = 0;
};

// NickelDissolve's runtime policy: hwtcon is supported, mxcfb and disp are best-effort.
// Unknown backends and unavailable display hooks leave animations disabled.
PageAnimationSupport animationSupport(const QByteArray &driver, bool enabled, bool hookAvailable);
PageAnimationSupport pageAnimationSupport();
AnimationPanel animationPanel(const QByteArray &product, const QByteArray &driver);
// This device's panel, read once from PRODUCT and the framebuffer driver.
AnimationPanel pageAnimationPanel();
bool pageAnimationsAvailable();
void armPageAnimation(int direction, const QRect &update, bool dark,
                      SweepMode mode = SweepMode::Partial, bool vertical = false);
void cancelPageAnimation();
PageAnimationResult pageAnimationResult();
bool pageAnimationSucceeded();
void beginPageRepair();
bool endPageRepair();
extern PageAnimation::Ioctl nextAnimationIoctl;

namespace platform {
bool ownsDisplayUpdate();
} // namespace platform

// Empty when Nickel owns the screen or the driver cannot report its size.
QSize refreshScreenSize(int fd);

// Expected size of the Qt 5 rotation clear before the next backing store flush.
extern thread_local QSize pendingRotationSize;
} // namespace kobalt

extern "C" int kobalt_animation_ioctl(int fd, unsigned long request, void *argument);
