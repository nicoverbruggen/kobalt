#include "stage.h"
#include "storage_check.h"
#include "publication/zip_directory.h"
#include "publication/zip_resource.h"
#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <unistd.h>

namespace kobalt::update {
namespace {
bool permitted(const QString &path)
{
    for (const auto &part : path.split('/')) {
        if (part.isEmpty() || part == "." || part == ".." || part.endsWith('.')
            || part.endsWith(' '))
            return false;
        for (const auto c : part)
            if (c.unicode() < 32 || QStringLiteral("\\:*?\"<>|").contains(c))
                return false;
    }
    return true;
}
} // namespace

bool stagePackage(QIODevice &archive, const QString &releases, const Package &release,
                  int installedBuild, QString &error, const Progress &progress,
                  const std::function<bool()> &available,
                  const std::function<bool(qint64)> &reserve)
{
    error = QStringLiteral("Could not stage the Kobo package");
    const QString prefix = QStringLiteral(".adds/kobalt/releases/current/package/");
    QTemporaryDir stage(QDir(releases).filePath(".download-XXXXXX"));
    zip::Directory directory;
    if (!stage.isValid() || !zip::readDirectory(archive, directory))
        return false;
    ZipResourceIndex index;
    const QDir dest(stage.path());
    QSet<QString> names;
    ZipResource manifest;
    const QString manifestPath = QStringLiteral(".adds/kobalt/releases/current/manifest.json");
    if (!manifest.open(archive, manifestPath, index, 1024 * 1024))
        return false;
    QByteArray bytes;
    while (manifest.valid() && !manifest.finished())
        bytes += manifest.next();
    QJsonObject files;
    int number = 0;
    if (!manifest.valid() || !readManifest(bytes, release.tag, QT_VERSION >> 16, files, &number))
        return false;
    // A legacy feed can omit the number even when the archive has one.
    if (number < 0 || (release.buildNumber && number != release.buildNumber)
        || (installedBuild && number && number <= installedBuild))
        return false;
    qint64 remaining = 512 * 1024 * 1024;
    qint64 total = 0;
    for (auto it = files.begin(); it != files.end(); ++it)
        total += qint64(it.value().toObject().value("size").toDouble());
    if (total > remaining || (reserve && !reserve(total + bytes.size())))
        return false;
    QSet<QString> folders;
    qint64 written = 0;
    if (progress)
        progress(Phase::Unpack, 0, total);
    int offset = 0;
    const auto &entries = directory.entries;
    for (int i = 0; i < directory.count; ++i) {
        if (entries.size() - offset < 46 || zip::field<quint32>(entries, offset) != 0x02014b50)
            return false;
        const auto length = zip::field<quint16>(entries, offset + 28);
        const auto next = offset + 46 + length + zip::field<quint16>(entries, offset + 30)
                + zip::field<quint16>(entries, offset + 32);
        if (next > entries.size())
            return false;
        const auto raw = entries.mid(offset + 46, length);
        const auto mode = zip::field<quint32>(entries, offset + 38) >> 16;
        offset = next;
        const auto name = QString::fromUtf8(raw);
        if (!name.startsWith(prefix) || name.endsWith('/'))
            continue;
        const auto relative = name.mid(prefix.size());
        if (name.toUtf8() != raw || !permitted(relative) || names.contains(relative.toCaseFolded())
            || ((mode & 0170000) && (mode & 0170000) != 0100000))
            return false;
        names.insert(relative.toCaseFolded());
        if (!relative.startsWith("libraries/") && !relative.startsWith("assets/"))
            return false;
        const auto expected = files.take(relative).toObject();
        if (expected.isEmpty()
            || (relative.startsWith("libraries/") && relative != "libraries/kobalt.so"))
            return false;
        const auto output = dest.filePath("package/" + relative);
        ZipResource stream;
        if (!stream.open(archive, name, index, remaining) || !dest.mkpath(QFileInfo(output).path()))
            return false;
        for (auto slash = relative.lastIndexOf('/'); slash >= 0;) {
            const auto folder = dest.filePath("package/" + relative.left(slash));
            if (folders.contains(folder))
                break;
            folders.insert(folder);
            if (!slash)
                break;
            slash = relative.lastIndexOf('/', slash - 1);
        }
        remaining -= stream.size();
        QFile file(output);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        while (!stream.finished() && stream.valid()) {
            if (available && !available()) {
                error = QStringLiteral("Device storage is no longer available");
                return false;
            }
            const auto bytes = stream.next();
            hash.addData(bytes);
            if (file.write(bytes) != bytes.size())
                return false;
            written += bytes.size();
            if (progress)
                progress(Phase::Unpack, written, total);
        }
        if (stream.size() != expected.value("size").toDouble()
            || hash.result().toHex() != expected.value("sha256").toString().toLatin1()
            || !stream.valid() || !file.flush() || fsync(file.handle()) != 0)
            return false;
    }
    if (offset != entries.size() || !files.isEmpty())
        return false;
    QFile manifestFile(dest.filePath("manifest.json"));
    if (!manifestFile.open(QIODevice::WriteOnly) || manifestFile.write(bytes) != bytes.size()
        || !manifestFile.flush() || fsync(manifestFile.handle()) != 0)
        return false;
    manifestFile.close();
    QFile version(dest.filePath("version"));
    const auto tag = release.tag.toUtf8();
    if (!version.open(QIODevice::WriteOnly) || version.write(tag) != tag.size() || !version.flush()
        || fsync(version.handle()) != 0)
        return false;
    version.close();
    // File sync alone does not persist the directory entries for the staged tree.
    folders.insert(dest.filePath("package"));
    for (const auto &folder : folders)
        if ((available && !available()) || !syncPath(QFile::encodeName(folder)))
            return false;
    if ((available && !available()) || !syncPath(QFile::encodeName(stage.path()))
        || !QDir(releases).rename(stage.path(), "incoming"))
        return false;
    stage.setAutoRemove(false);
    if (!syncPath(QFile::encodeName(releases)))
        return false;
    error.clear();
    return true;
}
} // namespace kobalt::update
