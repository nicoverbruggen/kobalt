#pragma once
#include <QImage>
#include <QString>

namespace kobalt {
struct BatteryStatus;

namespace library {
class Store;
}

namespace standalone {
class ReaderController;
QImage librarySleepFrame(const ReaderController &controller, const library::Store &store,
                         QSize screenSize, BatteryStatus battery, const QString &clock,
                         bool poweredOff);
} // namespace standalone
} // namespace kobalt
