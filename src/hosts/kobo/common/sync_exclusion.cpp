#include "sync_exclusion.h"
#include <QSettings>

namespace kobalt::nickel {
bool excludeKobaltFolder()
{
    // Nickel reads this file through QSettings too. Settings objects for one
    // file share their contents within the process, so Nickel sees the change.
    QSettings settings(QStringLiteral("/mnt/onboard/.kobo/Kobo/Kobo eReader.conf"),
                       QSettings::IniFormat);
    return excludeKobaltFolder(settings);
}

bool excludeKobaltFolder(QSettings &settings)
{
    const auto key = QStringLiteral("FeatureSettings/ExcludeSyncFolders");
    const auto current = settings.value(key).toString();
    const auto next = withKobaltFolder(current);
    if (next != current)
        settings.setValue(key, next);
    // Earlier builds kept the previous value here to restore it on removal.
    settings.remove(QStringLiteral("Kobalt/InstalledSyncExclusion"));
    settings.sync();
    return settings.status() == QSettings::NoError;
}
} // namespace kobalt::nickel
