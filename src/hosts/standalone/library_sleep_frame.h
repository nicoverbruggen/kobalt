#pragma once
#include <QImage>
#include <QString>

namespace kobalt {
struct BatteryStatus;

namespace library {
class Store;
}

class FileReaderController;

namespace standalone {
QImage librarySleepFrame(const FileReaderController &controller, const library::Store &store,
                         QSize screenSize, BatteryStatus battery, const QString &clock,
                         bool poweredOff);
} // namespace standalone
} // namespace kobalt
