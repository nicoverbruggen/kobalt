#include "native_ui.h"
#include <QMetaType>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#  include "../nickel-qt5/native_types.h"
#else
#  include "../nickel-qt6/native_types.h"
#endif

namespace kobalt::nickel {
QVariantMap nativePowerBook()
{
    static const auto manager =
            symbol<void *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    static const auto latest =
            symbol<Volume (*)(const void *)>("_ZNK22N3PowerWorkflowManager15getLatestVolumeEv");
    static const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const auto size = QMetaType::sizeOf(QMetaType::type("Volume"));
#else
    const auto size = nativeType(volumeType).sizeOf();
#endif
    if (size != int(sizeof(Volume)) || !manager || !latest || !values
        || !symbol<void *>("_ZN6VolumeD1Ev"))
        return {};
    const auto *power = manager();
    if (!power)
        return {};
    const auto volume = latest(power);
    return values(&volume);
}
} // namespace kobalt::nickel
