#include "book_cover.h"
#include "epub_raster.h"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>

namespace kobalt {
QImage decodeCover(const QByteArray &bytes, QSize maxCover, qint64 maxPixels)
{
    const auto *data = reinterpret_cast<const uint8_t *>(bytes.constData());
    if (raster::format(data, bytes.size()) != raster::Format::Other) {
        raster::Size size;
        if (raster::probe(data, bytes.size(), size) != raster::Status::Ready || size.width > 8192
            || size.height > 8192 || qint64(size.width) * size.height > maxPixels)
            return {};
        QImage image(int(size.width), int(size.height), QImage::Format_RGBA8888);
        if (image.isNull() || !raster::decode(data, bytes.size(), size, image.bits()))
            return {};
        auto target = image.size();
        if (target.width() > maxCover.width() || target.height() > maxCover.height())
            target.scale(maxCover, Qt::KeepAspectRatio);
        QImage result(target, QImage::Format_RGB32);
        if (result.isNull())
            return {};
        result.fill(Qt::white);
        QPainter painter(&result);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(result.rect(), image);
        painter.end();
        return result;
    }
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto size = reader.size();
    // Refuse images that would need a very large decode buffer.
    if (!size.isValid() || size.width() > 8192 || size.height() > 8192 || size.isEmpty()
        || qint64(size.width()) * size.height() > maxPixels)
        return {};
    if (size.width() > maxCover.width() || size.height() > maxCover.height())
        reader.setScaledSize(size.scaled(maxCover, Qt::KeepAspectRatio));
    auto image = reader.read();
    return image.isNull() ? QImage() : image.convertToFormat(QImage::Format_RGB32);
}
} // namespace kobalt
