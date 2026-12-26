#include "page_animation_hook.h"
#include "page_animation.h"
#include "support/diagnostics.h"
#include <dlfcn.h>
#include "framebuffer_driver.h"

extern "C" void *nh_dlhook(void *handle, const char *symbol, void *target);

namespace kobalt {
QSize refreshScreenSize(int fd)
{
    if (!platform::ownsDisplayUpdate())
        return {};
    // The framebuffer can rotate before Qt updates the window geometry.
    fb_var_screeninfo info{};
    if (::ioctl(fd, FBIOGET_VSCREENINFO, &info) != 0)
        return {};
    return { int(info.xres), int(info.yres) };
}

AnimationPanel pageAnimationPanel()
{
    return animationPanel(qgetenv("PRODUCT"), framebufferDriver());
}

PageAnimationSupport pageAnimationSupport()
{
#ifdef KOBALT_PAGE_ANIMATIONS
    return animationSupport(framebufferDriver(), true, nextAnimationIoctl != nullptr);
#else
    return PageAnimationSupport::Unavailable;
#endif
}

void installPageAnimationHook()
{
    // Older NickelHook mods, including released NickelDissolve builds, replace
    // a GOT entry without keeping its previous hook. Installing during plugin
    // discovery lets a later mod silently disconnect Kobalt. Wait for the
    // first reader or sleep frame after plugin discovery. Our loader preserves
    // the current entry, so stock reader updates still reach the other mod.
    // Install once: repeatedly inserting ourselves could create a hook cycle.
    static bool attempted = false;
    if (attempted)
        return;
    attempted = true;
    // Strong page turns use this hook even when sweeps are compiled out.
    if (pageAnimationPanel() == AnimationPanel::None)
        return;
    void *library = dlopen("/usr/local/Kobo/platforms/libkobo.so", RTLD_LAZY | RTLD_NOLOAD);
    if (library) {
        nextAnimationIoctl = reinterpret_cast<PageAnimation::Ioctl>(
                nh_dlhook(library, "ioctl", reinterpret_cast<void *>(kobalt_animation_ioctl)));
        dlclose(library);
    }
    diagnostic("animation-hook", { { "installed", bool(nextAnimationIoctl) } }, false);
}
} // namespace kobalt
