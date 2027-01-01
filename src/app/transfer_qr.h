#pragma once
#include <QImage>

namespace kobalt {
// One pixel per module, including a white four-module quiet zone.
QImage transferQr(const QString &url);
} // namespace kobalt
