#pragma once
#include <QByteArray>
#ifdef __linux__
#  include <linux/fb.h>
#  include <fcntl.h>
#  include <sys/ioctl.h>
#  include <sys/stat.h>
#  include <unistd.h>
#  include <cstring>
#endif

namespace kobalt {
// MediaTek panels (Clara BW and Colour, Libra Colour, Elipsa 2E) report
// "hwtcon". i.MX panels report a name that starts with "mxc_epdc".
inline bool mtkFramebuffer(const QByteArray &driver)
{
    return driver == "hwtcon";
}

inline bool colorKoboPanel(const QByteArray &product, const QByteArray &driver)
{
    return mtkFramebuffer(driver)
            && (product == "spaColour" || product == "spaKoboColour" || product == "monza"
                || product == "monzaKobo");
}

inline bool imxFramebuffer(const QByteArray &driver)
{
    return driver.startsWith("mxc_epdc");
}

#ifdef __linux__
// The original Elipsa exposes a blank fb0 id. Its e-ink updates go to
// Allwinner's separate display controller, not the framebuffer.
inline const QByteArray &framebufferDriver()
{
    static const QByteArray driver = [] {
        QByteArray result;
        const int fd = ::open("/dev/fb0", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            fb_fix_screeninfo info{};
            if (::ioctl(fd, FBIOGET_FSCREENINFO, &info) == 0) {
                result = QByteArray(info.id, int(strnlen(info.id, sizeof(info.id))));
                struct stat display{};
                if (result.isEmpty() && ::stat("/dev/disp", &display) == 0
                    && S_ISCHR(display.st_mode) && ::access("/sys/class/disp/disp", F_OK) == 0)
                    result = "disp";
            }
            ::close(fd);
        }
        return result;
    }();
    return driver;
}
#endif
} // namespace kobalt
