#include "reader_image.h"
#include "manifest.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

namespace kobalt::update {
namespace {
bool openRegular(QFile &file, qint64 maximum)
{
    const int fd = open(QFile::encodeName(file.fileName()).constData(),
                        O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return false;
    struct stat info;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0
        && info.st_size <= maximum && file.open(fd, QIODevice::ReadOnly, QFile::AutoCloseHandle))
        return true;
    close(fd);
    return false;
}
} // namespace

std::unique_ptr<QTemporaryDir> verifiedImage(const QString &directory, int qtMajor, QString &error)
{
    const QDir release(directory);
    QFile manifest(release.filePath("manifest.json"));
    QFile version(release.filePath("version"));
    QJsonObject files;
    error = QStringLiteral("Invalid installed Kobo package");
    if (!openRegular(manifest, 1024 * 1024) || !openRegular(version, 128)
        || !readManifest(manifest.readAll(), QString::fromLatin1(version.readAll()), qtMajor,
                         files))
        return {};
    const auto binary = files.value("libraries/kobalt.so").toObject();
    QFile library(release.filePath("package/libraries/kobalt.so"));
    constexpr qint64 limit = 512 * 1024 * 1024;
    if (!openRegular(library, limit))
        return {};
    // Verify the exact bytes the loader will map. A file on onboard storage
    // can change after a hash check, including during a later USB session.
    auto copy = std::make_unique<QTemporaryDir>(QDir::temp().filePath("kobalt-reader-XXXXXX"));
    if (!copy->isValid())
        return {};
    if (!QDir(copy->path()).mkdir("module"))
        return {};
    QFile image(copy->path() + "/module/kobalt.so");
    if (!image.open(QIODevice::WriteOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(64 * 1024, '\0');
    qint64 total = 0;
    for (;;) {
        const auto count = library.read(buffer.data(), buffer.size());
        if (!count)
            break;
        if (count < 0 || count > limit - total || image.write(buffer.constData(), count) != count)
            return {};
        hash.addData(QByteArray::fromRawData(buffer.constData(), int(count)));
        total += count;
    }
    if (!total || total != binary.value("size").toDouble()
        || hash.result().toHex() != binary.value("sha256").toString().toLatin1() || !image.flush())
        return {};
    error.clear();
    return copy;
}
} // namespace kobalt::update
