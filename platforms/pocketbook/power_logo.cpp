#include "power_logo.h"
#include "support/main_thread.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <inkview.h>
#include <memory>

namespace kobalt::pocketbook {
bool restorePowerLogo(const QString &backup)
{
    mainthread::blocking("PocketBook power-off logo selection");
    QFile stored(backup);
    if (!stored.exists())
        return true;
    if (QFileInfo(backup).isSymLink() || !QFileInfo::exists(QStringLiteral(GLOBALCONFIGFILE)))
        return false;
    const auto config = std::unique_ptr<iconfig, decltype(&CloseConfigNoSave)>(
            OpenConfig(GLOBALCONFIGFILE, nullptr), CloseConfigNoSave);
    if (!config)
        return false;
    const QByteArray current = ReadString(config.get(), "offlogo", "@default_off_logo");
    const QByteArray kobaltLogo = "Kobalt";
    if (!stored.open(QIODevice::ReadOnly))
        return false;
    const auto record = stored.read(1057);
    const auto original = record.mid(32);
    if (record.size() < 32 || original.size() > 1024 || original.contains('\0')
        || QCryptographicHash::hash(original, QCryptographicHash::Sha256) != record.left(32)
        || stored.error() != QFile::NoError)
        return false;
    stored.close();
    if (current == kobaltLogo && current != original) {
        WriteString(config.get(), "offlogo", original.constData());
        if (!SaveConfig(config.get()))
            return false;
    }
    // A selection made in PocketBook Settings while Kobalt was active wins.
    return stored.remove();
}
} // namespace kobalt::pocketbook
