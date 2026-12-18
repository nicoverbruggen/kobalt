#pragma once
#include "book_menu.h"
#include "book_protection.h"
#include "native_symbol.h"

namespace kobalt::nickel {
// Only the host chooses which kind of provider may see a book. A direct
// route permits metadata matching. Nickel still authorizes the actual open.
inline ReaderBookRoute classifyBookAccess(const QString &identity, BookAccess &access)
{
    static const auto device = symbol<void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    static const auto dbName = symbol<const QString &(*)(const void *)>("_ZNK6Device9getDbNameEv");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    static const auto connection =
            symbol<QSqlDatabase (*)(QString, bool)>("_ZN15DatabaseAdapter12dbConnectionE7QStringb");
#else
    static const auto connection = symbol<QSqlDatabase (*)(const QString &, bool)>(
            "_ZN15DatabaseAdapter12dbConnectionERK7QStringb");
#endif
    const auto current = device ? device() : nullptr;
    const auto database =
            current && dbName && connection ? connection(dbName(current), false) : QSqlDatabase();
    switch (bookProtection(database, identity)) {
    case BookProtection::None:
        access = BookAccess::Local;
        return ReaderBookRoute::Direct;
    case BookProtection::Kobo: {
        static const auto isTolino = symbol<bool (*)(const void *)>("_ZNK6Device8isTolinoEv");
        if (!current || !isTolino || isTolino(current))
            return ReaderBookRoute::Protected;
        access = BookAccess::Native;
        return ReaderBookRoute::Direct;
    }
    case BookProtection::Other:
        return ReaderBookRoute::Protected;
    case BookProtection::Unavailable:
        return ReaderBookRoute::Unsupported;
    }
    return ReaderBookRoute::Unsupported;
}
} // namespace kobalt::nickel
