#pragma once
#include <QImage>

namespace kobalt {
QImage decodeCover(const QByteArray &bytes, QSize maxCover, qint64 maxPixels = 8192LL * 8192);
}
