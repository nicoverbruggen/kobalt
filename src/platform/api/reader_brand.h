#pragma once
#include <QString>

namespace kobalt {
enum class ReaderBrand { Other, Kobo, Tolino, PocketBook };

inline QString readerBrandName(ReaderBrand brand)
{
    switch (brand) {
    case ReaderBrand::Kobo:
        return QStringLiteral("Kobo");
    case ReaderBrand::Tolino:
        return QStringLiteral("Tolino");
    case ReaderBrand::PocketBook:
        return QStringLiteral("PocketBook");
    default:
        return {};
    }
}
} // namespace kobalt
