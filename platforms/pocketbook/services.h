#pragma once

#include "platform/api/reader_host_services.h"

class QOrientationSensor;

namespace kobalt::pocketbook {
QString userDictionaries(const QString &profile);
QOrientationSensor *orientationSensor(QObject *parent);
int physicalPageKey(int direction);
ReaderHostServices services(const QString &profile);
} // namespace kobalt::pocketbook
