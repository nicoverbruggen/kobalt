#include "platforms/pocketbook/sleep_art.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QTemporaryDir>

using namespace kobalt::pocketbook;

static void check(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}

static QByteArray contents(const QString &path)
{
    QFile file(path);
    check(file.open(QIODevice::ReadOnly), "Read fixture");
    return file.readAll();
}

static void put(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "Write fixture");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    const auto path = directory.filePath("resources/Line/taskmgr_lock_background.bmp");
    const auto backup = directory.filePath("kobalt/lock");
    check(QDir().mkpath(QFileInfo(path).path()) && QDir().mkpath(QFileInfo(backup).path()),
          "Create fixture");
    auto restore = [&] { return restoreFirmwareArtwork(path, backup); };
    auto hash = [](const QByteArray &bytes) {
        return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    };
    auto install = [&](bool hadOriginal) {
        const QByteArray original = hadOriginal ? "original" : "";
        const QByteArray record = (hadOriginal ? "1" : "0") + original;
        put(backup, hash(record) + record);
        put(backup + ".hashes", hash(original) + hash("kobalt"));
        put(path, "kobalt");
    };
    check(restore() == ArtworkResult::Unchanged, "Fresh installation creates no lock artwork");
    install(true);
    check(restore() == ArtworkResult::Changed && contents(path) == "original", "Restore original");
    install(false);
    check(restore() == ArtworkResult::Changed && !QFile::exists(path), "Remove owned override");
    install(true);
    put(path, "user replacement");
    check(restore() == ArtworkResult::Unchanged && contents(path) == "user replacement"
                  && !QFile::exists(backup),
          "Relinquish an externally changed bitmap");
    install(true);
    put(backup, "broken");
    check(restore() == ArtworkResult::Failed && contents(path) == "kobalt",
          "Keep damaged backup for recovery");
}
