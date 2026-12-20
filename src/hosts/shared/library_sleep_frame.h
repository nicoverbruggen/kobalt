#pragma once
#include <QImage>
#include <QString>

namespace kobalt {
struct BatteryStatus;

namespace library {
class Store;
}

class ReaderLifecycleController;

namespace shell {
QImage librarySleepFrame(const ReaderLifecycleController &controller, const library::Store &store,
                         QSize screenSize, BatteryStatus battery, const QString &clock,
                         bool poweredOff);
} // namespace shell
} // namespace kobalt
