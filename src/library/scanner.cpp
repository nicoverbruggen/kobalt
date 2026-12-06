#include "scanner.h"
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
#include <QStorageInfo>
#endif
#include "support/qt_compat.h"
#include "book_metadata.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include "support/main_thread.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>

namespace kobalt::library {
namespace {
// QThread::create arrived in Qt 5.10; firmware 4 has Qt 5.2.
class FunctionThread final : public QThread
{
public:
    explicit FunctionThread(std::function<void()> body) : body(std::move(body)) { }

protected:
    void run() override { body(); }

private:
    std::function<void()> body;
};
} // namespace

bool isBookName(const QString &name)
{
    return !name.startsWith('.')
            && (name.endsWith(QLatin1String(".epub"), Qt::CaseInsensitive)
                || name.endsWith(QLatin1String(".epub3"), Qt::CaseInsensitive));
}

QString saveCover(const QString &directory, const QImage &cover)
{
    if (cover.isNull())
        return {};
    // Qt 5.2 has no QUuid::WithoutBraces.
    const auto name = QUuid::createUuid().toString().mid(1, 36) + ".png";
    QSaveFile file(directory + '/' + name);
    return file.open(QIODevice::WriteOnly) && cover.save(&file, "PNG") && file.commit() ? name
                                                                                        : QString();
}

bool LocalSource::skippedFolder(const QString &directory) const
{
    for (const auto &kept : options.kept)
        if (directory == kept || directory.startsWith(kept + '/'))
            return false;
    return QFileInfo(directory).fileName().startsWith('.');
}

bool LocalSource::available(const QString &folder) const
{
    if (options.removableRoot.isEmpty() || folder != options.removableRoot)
        return true;
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
    return QStorageInfo(folder).rootPath() == folder;
#else
    // Kobo firmware 4 has Qt 5.2 and does not configure a removable root.
    return false;
#endif
}

bool LocalSource::list(const Folder &folder, QVector<Entry> &files,
                       const std::atomic<bool> &cancelled)
{
    const QFileInfo root(folder.key);
    if (!root.isDir() || !root.isReadable() || !available(folder.key))
        return false;
    // Hidden folders are never entered, apart from the way to a kept folder
    // inside them, so a large cache costs no listing. Symbolic
    // links are not followed, so a link back up the tree cannot repeat the walk.
    const auto filters = QDir::Files | QDir::Dirs | QDir::Hidden | QDir::Readable
            | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    QStringList pending{ root.absoluteFilePath() };
    while (!pending.isEmpty() && !cancelled.load()) {
        const QDir directory(pending.takeLast());
        for (const auto &info : directory.entryInfoList(filters, QDir::Name)) {
            if (cancelled.load())
                break;
            const auto path = info.absoluteFilePath();
            if (info.isDir()) {
                if (!skippedFolder(path)) {
                    pending.append(path);
                    continue;
                }
                // Enter a hidden folder only on the way to a kept one.
                for (const auto &kept : options.kept)
                    if (kept.startsWith(path + '/') && QFileInfo(kept).isDir()
                        && !pending.contains(kept))
                        pending.append(kept);
                continue;
            }
            if (info.fileName().startsWith('.'))
                continue;
            if (!isBookName(info.fileName()) || (options.excluded && options.excluded(path)))
                continue;
            files.append({ path, folder.key, info.fileName(), info.size(),
                           info.lastModified().toMSecsSinceEpoch() });
        }
    }
    return !cancelled.load() && available(folder.key);
}

std::unique_ptr<QIODevice> LocalSource::open(const Entry &entry)
{
    auto file = std::make_unique<QFile>(entry.key);
    if (!file->open(QIODevice::ReadOnly))
        return {};
    return file;
}

Scanner::Scanner(std::shared_ptr<Source> source, QString coverDirectory, QObject *parent)
    : QObject(parent), source(std::move(source)), covers(std::move(coverDirectory))
{
}

Scanner::~Scanner()
{
    listed = {};
    read = {};
    finished = {};
    finish();
}

void Scanner::finish()
{
    if (!worker)
        return;
    cancelled->store(true);
    mainthread::blocking("library-scan-finish");
    worker->wait();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

void Scanner::start(const Index &index, QVector<Folder> folders, QStringList singles)
{
    if (worker)
        return;
    cancelled = std::make_shared<std::atomic<bool>>(false);
    QPointer<Scanner> guard(this);
    auto stop = cancelled;
    auto access = source;
    const auto directory = covers;
    worker = new FunctionThread([guard, stop, access, directory, index, folders, singles] {
        QDir().mkpath(directory);
        const auto deliver = [guard](std::function<void(Scanner &)> call) {
            qt::invoke(guard.data(), [guard, call] {
                if (guard)
                    call(*guard);
            });
        };
        const auto readEntry = [&](Source &reader, const Entry &entry) {
            Book book;
            book.key = entry.key;
            book.folder = entry.folder;
            book.name = entry.name;
            book.size = entry.size;
            book.modified = entry.modified;
            auto device = reader.open(entry);
            if (!device)
                return;
            const auto metadata = readBookMetadata(*device);
            book.hidden = metadata.result != BookMetadata::Result::Ok;
            if (book.hidden && (entry.folder.isEmpty() || !reader.available(entry.folder)))
                return;
            book.title = metadata.title;
            book.author = metadata.author;
            book.series = metadata.series;
            book.seriesIndex = metadata.seriesIndex;
            book.metadata = metadataVersion;
            mainthread::blocking("library-scan-cover");
            book.cover = saveCover(directory, metadata.cover);
            deliver([book](Scanner &scanner) {
                if (scanner.read)
                    scanner.read(book);
            });
        };
        LocalSource local;
        for (const auto &key : singles) {
            if (stop->load())
                return;
            const QFileInfo file(key);
            readEntry(local,
                      { key,
                        {},
                        file.fileName(),
                        file.size(),
                        file.lastModified().toMSecsSinceEpoch() });
        }
        for (const auto &folder : folders) {
            if (stop->load())
                return;
            QVector<Entry> files;
            if (!access->list(folder, files, *stop))
                continue;
            const auto plan = index.plan(folder.key, files);
            const auto removed = plan.removed;
            const auto key = folder.key;
            deliver([key, removed](Scanner &scanner) {
                if (scanner.listed)
                    scanner.listed(key, removed);
            });
            for (const auto &entry : plan.read) {
                if (stop->load())
                    return;
                readEntry(*access, entry);
            }
        }
    });
    connect(worker, &QThread::finished, this, [this] {
        worker->deleteLater();
        worker = nullptr;
        cancelled.reset();
        if (finished)
            finished();
    });
    worker->start(QThread::LowPriority);
}
} // namespace kobalt::library
