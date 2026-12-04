#include "platforms/pocketbook/sleep_art.h"
#include <QCoreApplication>
#include <QFile>
#include <QImageReader>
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
    QImage frame(100, 160, QImage::Format_RGB32);
    frame.fill(QColor(160, 25, 30));
    auto apply = [&](const QImage &image, bool color = false) {
        return updateFirmwareArtwork(path, backup, image, color);
    };
    check(apply({}) == ArtworkResult::Unchanged && !QFile::exists(backup),
          "Stock creates no files");
    check(apply(frame) == ArtworkResult::Changed, "Install grayscale image");
    const auto gray = QImageReader(path).read();
    check(gray.size() == frame.size()
                  && gray.pixel(0, 0)
                          == frame.convertToFormat(QImage::Format_Grayscale8).pixel(0, 0),
          "Firmware BMP carries the grayscale pixels");
    check(apply(frame) == ArtworkResult::Unchanged, "Skip identical artwork");
    check(apply({}) == ArtworkResult::Changed && !QFile::exists(path) && !QFile::exists(backup),
          "Stock restores the missing override");
    const QByteArray original("existing user image");
    put(path, original);
    check(apply(frame, true) == ArtworkResult::Changed
                  && QImageReader(path).read().pixel(0, 0) == frame.pixel(0, 0),
          "Keep RGB pixels");
    frame.fill(Qt::black);
    check(apply(frame) == ArtworkResult::Changed && apply({}) == ArtworkResult::Changed
                  && contents(path) == original,
          "Restore the original after later frame changes");
    check(apply(frame) == ArtworkResult::Changed, "Reinstall custom artwork");
    put(path, "a change made outside Kobalt");
    check(apply({}) == ArtworkResult::Failed && contents(path) == "a change made outside Kobalt",
          "Preserve the user's independent change");
    put(backup, "broken");
    check(apply(frame) == ArtworkResult::Failed && contents(path) == "a change made outside Kobalt",
          "Refuse to replace artwork without a usable backup");
}
