#include "sleep_art.h"
#include "support/main_thread.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace kobalt::pocketbook {
namespace {
constexpr int maximumSize = 24 * 1024 * 1024;

QByteArray hash(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool read(const QString &path, QByteArray &bytes, bool &exists)
{
    const QFileInfo info(path);
    if (info.isSymLink())
        return false;
    exists = info.exists();
    if (!exists)
        return true;
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly) || file.size() > maximumSize)
        return false;
    bytes = file.read(maximumSize + 1);
    return file.error() == QFile::NoError && bytes.size() == file.size()
            && bytes.size() <= maximumSize;
}

bool replace(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
            && file.write(bytes) == bytes.size() && file.commit();
}

} // namespace

ArtworkResult restoreFirmwareArtwork(const QString &target, const QString &backup)
{
    mainthread::blocking("PocketBook firmware artwork");
    QByteArray saved;
    bool savedExists = false;
    if (!read(backup, saved, savedExists))
        return ArtworkResult::Failed;
    if (!savedExists)
        return ArtworkResult::Unchanged;
    QByteArray current;
    bool exists = false;
    if (!read(target, current, exists))
        return ArtworkResult::Failed;
    const auto journal = backup + ".hashes";
    QByteArray hashes;
    bool journalExists = false;
    if (!read(journal, hashes, journalExists) || (journalExists && hashes.size() != 64))
        return ArtworkResult::Failed;
    const auto currentHash = hash(current);
    // Older packages recorded both hashes before replacing the bitmap. Either
    // complete file belongs to Kobalt if power failed during that write.
    const bool owned = exists && journalExists
            && (hashes.left(32) == currentHash || hashes.mid(32) == currentHash);
    if (saved.size() < 33 || (saved[32] != '0' && saved[32] != '1')
        || hash(saved.mid(32)) != saved.left(32))
        return ArtworkResult::Failed;
    const bool originallyPresent = saved[32] == '1';
    if (owned && !(originallyPresent ? replace(target, saved.mid(33)) : QFile::remove(target)))
        return ArtworkResult::Failed;
    if ((journalExists && !QFile::remove(journal)) || !QFile::remove(backup))
        return ArtworkResult::Failed;
    return owned ? ArtworkResult::Changed : ArtworkResult::Unchanged;
}
} // namespace kobalt::pocketbook
