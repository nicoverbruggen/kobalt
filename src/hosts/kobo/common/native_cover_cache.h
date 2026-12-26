#pragma once
#include <QFile>
#include <QImageReader>
#include <QString>

namespace kobalt::nickel {
// Nickel names the two folders after Qt 4's string hash of the image id.
inline QString nativeCoverPath(const QString &imageId, const QString &variant)
{
    if (imageId.isEmpty() || imageId.contains('/') || imageId.contains(QChar::Null))
        return {};
    uint hash = 0;
    for (const char byte : imageId.toUtf8()) {
        hash = (hash << 4) + static_cast<unsigned char>(byte);
        hash ^= (hash & 0xf0000000) >> 23;
        hash &= 0x0fffffff;
    }
    return QStringLiteral("/mnt/onboard/.kobo-images/%1/%2/")
                   .arg(hash & 0xff)
                   .arg((hash & 0xff00) >> 8)
            + imageId + QStringLiteral(" - ") + variant + QStringLiteral(".parsed");
}

// Decodes no larger than the screen needs.
inline QImage readNativeSleepCover(const QString &path, QSize screen)
{
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > 20 * 1024 * 1024)
        return {};
    QImageReader reader(&file);
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192)
        return {};
    if (size.width() > screen.width() || size.height() > screen.height())
        reader.setScaledSize(size.scaled(screen, Qt::KeepAspectRatio));
    return reader.read();
}

} // namespace kobalt::nickel
