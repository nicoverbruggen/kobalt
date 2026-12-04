#include "power_logo.h"
#include "support/main_thread.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <inkview.h>
#include <memory>

namespace kobalt::pocketbook {
bool selectPowerLogo(const QString &backup, bool enabled)
{
    mainthread::blocking("PocketBook power-off logo selection");
    QFile stored(backup);
    if (!enabled && !stored.exists())
        return true;
    if (QFileInfo(backup).isSymLink() || !QFileInfo::exists(QStringLiteral(GLOBALCONFIGFILE)))
        return false;
    const auto config = std::unique_ptr<iconfig, decltype(&CloseConfigNoSave)>(
            OpenConfig(GLOBALCONFIGFILE, nullptr), CloseConfigNoSave);
    if (!config)
        return false;
    const QByteArray current = ReadString(config.get(), "offlogo", "@default_off_logo");
    const QByteArray kobaltLogo = "Kobalt";
    QByteArray original;
    if (stored.exists()) {
        if (!stored.open(QIODevice::ReadOnly))
            return false;
        const auto record = stored.read(1057);
        original = record.mid(32);
        if (record.size() < 32 || original.size() > 1024 || original.contains('\0')
            || QCryptographicHash::hash(original, QCryptographicHash::Sha256) != record.left(32)
            || stored.error() != QFile::NoError)
            return false;
        stored.close();
    } else {
        if (current == kobaltLogo)
            return true;
        const auto bytes = QCryptographicHash::hash(current, QCryptographicHash::Sha256) + current;
        QSaveFile record(backup);
        if (current.size() > 1024 || !QDir().mkpath(QFileInfo(backup).absolutePath())
            || !record.open(QIODevice::WriteOnly) || record.write(bytes) != bytes.size()
            || !record.commit())
            return false;
        original = current;
    }
    const auto desired = enabled ? kobaltLogo : original;
    if (current != desired && current == (enabled ? original : kobaltLogo)) {
        WriteString(config.get(), "offlogo", desired.constData());
        if (!SaveConfig(config.get()))
            return false;
    }
    // A selection made in PocketBook Settings while Kobalt was active wins.
    return enabled ? current == original || current == kobaltLogo : stored.remove();
}
} // namespace kobalt::pocketbook
