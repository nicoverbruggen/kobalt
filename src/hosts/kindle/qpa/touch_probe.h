#pragma once

#ifdef __linux__
#  include "touch_state.h"
#  include <QDir>
#  include <QFile>
#  include <fcntl.h>
#  include <linux/input.h>
#  include <sys/ioctl.h>
#  include <unistd.h>

namespace kindle {
struct TouchAxes
{
    input_absinfo x{}, y{};
    int slotCount = 0;
};

inline QStringList touchDevices()
{
    const QString selected = qEnvironmentVariable("KOBALT_KINDLE_TOUCH_DEVICE");
    if (!selected.isEmpty())
        return { selected };
    const QDir input(QStringLiteral("/dev/input"));
    QStringList devices;
    for (const QString &name :
         input.entryList({ QStringLiteral("event*") }, QDir::System | QDir::Files, QDir::Name))
        devices << input.filePath(name);
    return devices;
}

inline bool readTouchAxes(int fd, TouchAxes &touch)
{
    unsigned char axes[(ABS_MAX + 8) / 8]{};
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(axes)), axes) < 0)
        return false;
    const auto hasAxis = [&axes](unsigned axis) { return axes[axis / 8] & (1U << (axis % 8)); };
    if (!hasAxis(ABS_MT_POSITION_X) || !hasAxis(ABS_MT_POSITION_Y)
        || ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &touch.x) < 0
        || ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &touch.y) < 0
        || touch.x.maximum <= touch.x.minimum || touch.y.maximum <= touch.y.minimum)
        return false;

    // Some packet-based drivers answer queries for unadvertised axes.
    if (hasAxis(ABS_MT_SLOT)) {
        input_absinfo slot{};
        if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) < 0 || slot.minimum != 0 || slot.maximum < 0
            || slot.maximum >= TouchState::maximumSlots)
            return false;
        touch.slotCount = slot.maximum + 1;
    }
    return true;
}
} // namespace kindle
#endif
