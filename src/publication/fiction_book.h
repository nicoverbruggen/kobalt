#pragma once
#include "book_provider.h"

namespace kobalt {
QByteArray inspectFictionBook(QByteArray bytes, qint64 limit, BookPreview *preview, QSize maxCover);
}
