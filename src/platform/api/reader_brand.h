#pragma once
#include <QString>

namespace kobalt {
enum class ReaderBrand { Other, Kobo, Tolino };

inline QString readerBrandName(ReaderBrand brand)
{
    switch (brand) {
    case ReaderBrand::Kobo:
        return QStringLiteral("Kobo");
    case ReaderBrand::Tolino:
        return QStringLiteral("Tolino");
    default:
        return {};
    }
}
}
