#pragma once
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

} // namespace kobalt::nickel
