#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

class QObject;
class QRunnable;

namespace kobalt::storage {
// Removes regular .png files from the disposable preview directory without
// decoding them. Leaves other extensions, subdirectories and symlinks alone.
// Run before library scanning, or on a worker thread. False means a directory
// was unsafe or a file could not be removed.
bool migratePreviews(const QString &directory, bool requireScan = false);
// Removes the private .preview files in `directory` and in its direct
// subfolders, such as the Activity covers. Writes storage: run it on a worker
// thread. False when a file could not be removed.
bool removePreviewFiles(const QString &directory);
// A pending scan survives interruption between file removal and Nickel's scan.
bool previewMigrationNeedsScan(const QString &directory);
// Called after Nickel reports scan completion. Writes the marker on the worker.
void completePreviewMigration(const QString &directory);

// Activity holds the book open while it reads the cover. Submit the whole
// job on the GUI thread so USB can stop new work and drain both workers.
void queueCoverPreview(std::unique_ptr<QRunnable> job);
void blockPreviewWork(bool blocked);
bool previewWorkPending();
void finishPreviewWork();

// Writes a finished preview as a PNG with a private .preview name in `directory`, then
// removes the files written longest ago until the directory holds at most
// `limit` bytes. Writes storage: run it on a worker thread.
bool writePreview(const QString &directory, const QByteArray &key, const QImage &image,
                  qint64 limit);
// The preview stored for `key`, or a null image when there is none or the
// file is too large or does not decode.
QImage readPreview(const QString &directory, const QByteArray &key);

// Finished preview tiles, such as the All presets grid's, kept in memory and
// in `directory`, so a later gallery, in this run or a later one, shows them
// without the engine. A disposable cache: a key names everything that decides
// a tile's pixels, and file names hash it with the store's format version.
// Grey tiles are held with one byte per pixel, in memory and on storage.
// The API is for the GUI thread. Storage work runs in order on one worker
// thread, so the GUI thread never reads or writes storage.
class PreviewStore
{
public:
    static constexpr qint64 memoryLimit = 4 * 1024 * 1024;
    static constexpr qint64 storageLimit = 4 * 1024 * 1024;

    explicit PreviewStore(QString directory);

    // A hit marks the tile as recently used. Pass nullptr to skip unpacking it.
    bool find(const QByteArray &key, QImage *image);
    // Reads the keys that memory lacks from storage and keeps the tiles it
    // finds in memory. Then calls `done` on the GUI thread, unless `context`
    // was destroyed first or USB cancelled the queued load.
    void load(const QVector<QByteArray> &keys, QObject *context, std::function<void()> done);
    // Keeps the tile in memory and writes it to storage in the background.
    void insert(const QByteArray &key, const QImage &image);

    qint64 memoryBytes() const;

private:
    struct Entry
    {
        QByteArray key;
        QImage image;
        qint64 bytes;
    };

    struct Memory
    {
        // Most recently used first.
        QList<Entry> entries;
        void keep(const QByteArray &key, const QImage &image);
    };

    QString directory;
    std::shared_ptr<Memory> memory;
};
} // namespace kobalt::storage
