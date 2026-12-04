#include "sleep_art.h"
#include "support/main_thread.h"
#include <QBuffer>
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

QByteArray bitmap(const QImage &image, bool color)
{
    if (image.sizeInBytes() > maximumSize)
        return {};
    QImage converted =
            image.convertToFormat(color ? QImage::Format_RGB888 : QImage::Format_Grayscale8);
    if (!color) {
        converted.reinterpretAsFormat(QImage::Format_Indexed8);
        QList<QRgb> palette;
        for (int i = 0; i < 256; ++i)
            palette.append(qRgb(i, i, i));
        converted.setColorTable(palette);
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !converted.save(&buffer, "BMP"))
        return {};
    return bytes;
}
} // namespace

ArtworkResult updateFirmwareArtwork(const QString &target, const QString &backup,
                                    const QImage &image, bool color)
{
    mainthread::blocking("PocketBook firmware artwork");
    QByteArray saved;
    bool savedExists = false;
    if (!read(backup, saved, savedExists))
        return ArtworkResult::Failed;
    if (!savedExists && image.isNull())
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
    // Record both sides before replacing the bitmap. If a power loss splits
    // the two writes, either complete file is still recognized on restart.
    const bool owned = exists && journalExists
            && (hashes.left(32) == currentHash || hashes.mid(32) == currentHash);
    QByteArray original;
    bool originallyPresent = exists;
    if (savedExists) {
        if (saved.size() < 33 || (saved[32] != '0' && saved[32] != '1')
            || hash(saved.mid(32)) != saved.left(32))
            return ArtworkResult::Failed;
        originallyPresent = saved[32] == '1';
        original = saved.mid(33);
        if (!owned && (exists != originallyPresent || current != original))
            return ArtworkResult::Failed;
    } else {
        if (journalExists)
            return ArtworkResult::Failed;
        original = current;
    }

    if (image.isNull()) {
        if (owned && !(originallyPresent ? replace(target, original) : QFile::remove(target)))
            return ArtworkResult::Failed;
        if ((journalExists && !QFile::remove(journal)) || !QFile::remove(backup))
            return ArtworkResult::Failed;
        return owned ? ArtworkResult::Changed : ArtworkResult::Unchanged;
    }
    const auto next = bitmap(image, color);
    if (next.isEmpty() || next.size() > maximumSize)
        return ArtworkResult::Failed;
    if (next == current)
        return ArtworkResult::Unchanged;
    if (!savedExists) {
        const auto record = QByteArray(1, exists ? '1' : '0') + current;
        if (record.size() + 32 > maximumSize || !replace(backup, hash(record) + record))
            return ArtworkResult::Failed;
    }
    if (!replace(journal, currentHash + hash(next)) || !replace(target, next))
        return ArtworkResult::Failed;
    return ArtworkResult::Changed;
}
} // namespace kobalt::pocketbook
