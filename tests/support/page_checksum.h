#pragma once

#include "check.h"
#include <QByteArray>
#include <QImage>
#include <QString>
#include <xxhash.h>
#include <cstring>

namespace kobalt::test {
// Compare the entire buffer, including the fourth byte of each RGB32 pixel.
inline bool samePixels(const QImage &a, const QImage &b)
{
    return !a.isNull() && a.size() == b.size() && a.format() == b.format()
            && a.bytesPerLine() == b.bytesPerLine()
            && std::memcmp(a.constBits(), b.constBits(), a.sizeInBytes()) == 0;
}

// A parity run can visit hundreds of pages before the second layout starts.
// Keep a 128-bit fingerprint of every frame so we can release the pixels.
inline QByteArray pageDigest(const QImage &image)
{
    require(!image.isNull() && image.depth() == 32 && image.bytesPerLine() == image.width() * 4,
            "Expected a packed 32-bit page");
    const auto hash = XXH3_128bits(image.constBits(), image.sizeInBytes());
    XXH128_canonical_t bytes;
    XXH128_canonicalFromHash(&bytes, hash);
    return QByteArray(reinterpret_cast<const char *>(bytes.digest), sizeof(bytes.digest));
}

inline QString pageChecksum(const QImage &image)
{
    return QString::fromLatin1(pageDigest(image).toHex());
}
} // namespace kobalt::test
