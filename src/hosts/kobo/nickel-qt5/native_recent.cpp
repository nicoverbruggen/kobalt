#include "hosts/kobo/common/native_recent.h"
#include "hosts/kobo/common/book_menu.h"
#include "native_types.h"
#include <QMetaType>
#include <QPointer>
#include <new>

namespace kobalt::nickel {
namespace {
struct RecentApi
{
    Volume (*get)(const QString &, const QString &) =
            symbol<decltype(get)>("_ZN13VolumeManager7getByIdERK7QStringS2_");
    void *(*device)() = symbol<decltype(device)>("_ZN6Device16getCurrentDeviceEv");
    const QString &(*dbName)(const void *) = symbol<decltype(dbName)>("_ZNK6Device9getDbNameEv");
    bool (*canRead)(const Volume &) =
            symbol<decltype(canRead)>("_ZN13VolumeManager7canReadERK6Volume");
    void (*construct)(void *, QObject *, const Volume &) =
            symbol<decltype(construct)>("_ZN19ReadBookActionProxyC1EP7QObjectRK6Volume");
    void (*select)(QObject *) = symbol<decltype(select)>("_ZN19ReadBookActionProxy10onSelectedEv");

    // ReadBookActionProxy has no registered value type. Check the allocation
    // in this firmware's ActionProxyMixin::readBookProxy before constructing it.
    static constexpr size_t bytes = 52;

    bool available() const
    {
        const auto factory =
                symbol<quintptr>("_ZN16ActionProxyMixin13readBookProxyEP7QObjectRK6Volume");
        if (!(factory & 1) || !get || !device || !dbName || !canRead || !construct || !select
            || !symbol<void *>("_ZN6VolumeD1Ev") || !symbol<void *>("_ZN19ReadBookActionProxyD0Ev")
            || QMetaType::sizeOf(QMetaType::type("Volume")) != int(sizeof(Volume)))
            return false;
        const auto *code = reinterpret_cast<const quint16 *>(factory - 1);
        // Thumb: movs r0, #size before operator new.
        return code[22] == (0x2000 | bytes) && code[23] == 0x603a && code[24] == 0x6079;
    }
};

const RecentApi &api()
{
    static const RecentApi instance;
    return instance;
}

bool withRecentVolume(const QString &identity, RecentReader reader,
                      const std::function<void(const Volume &)> &use)
{
    const auto &native = api();
    const auto *device = recentOpeningAvailable() ? native.device() : nullptr;
    if (!device || identity.isEmpty())
        return false;
    const auto volume = native.get(identity, native.dbName(device));
    if (!matchesRecentBook(&volume, identity, reader) || !native.canRead(volume))
        return false;
    if (use)
        use(volume);
    return true;
}
} // namespace

bool recentOpeningAvailable()
{
    return api().available();
}

bool canOpenRecentVolume(const QString &identity, RecentReader reader)
{
    return withRecentVolume(identity, reader, {});
}

bool openRecentVolume(const QString &identity, QObject *parent, QPointer<QObject> &action,
                      LibraryOpening opening)
{
    bool dispatched = false;
    withRecentVolume(identity, opening.reader, [&](const Volume &volume) {
        auto *storage = ::operator new(RecentApi::bytes, std::nothrow);
        if (!storage)
            return;
        api().construct(storage, parent, volume);
        action = static_cast<QObject *>(storage);
        chooseReaderForOpening(identity, opening);
        dispatched = true;
        api().select(action);
    });
    return dispatched;
}
} // namespace kobalt::nickel
