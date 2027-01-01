#pragma once
#include <QImage>

namespace kobalt {
QImage decodeCover(const QByteArray &bytes, QSize maxCover);
}
