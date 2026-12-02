#include "scanner.h"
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
    return name.endsWith(QLatin1String(".epub"), Qt::CaseInsensitive) && !name.startsWith('.');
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

bool isEpubFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    // The EPUB container stores "mimetype" first and uncompressed. Its local
    // file header holds the name length at 26 and the extra length at 28;
    // the name follows at 30, then the extra field, then the data.
    static const QByteArray name("mimetype"), type("application/epub+zip");
    const auto header = file.read(30);
    if (header.size() < 30 || !header.startsWith("PK\x03\x04") || quint8(header[26]) != name.size()
        || quint8(header[27]) != 0)
        return false;
    const int extra = quint8(header[28]) | quint8(header[29]) << 8;
    if (file.read(name.size()) != name || !file.seek(30 + name.size() + extra))
        return false;
    return file.read(type.size()) == type;
}

bool LocalSource::skippedFolder(const QString &directory) const
{
    for (const auto &skipped : options.skipped)
        if (directory == skipped || directory.startsWith(skipped + '/'))
            return true;
    return false;
}

bool LocalSource::list(const Folder &folder, QVector<Entry> &files,
                       const std::atomic<bool> &cancelled)
{
    const QFileInfo root(folder.key);
    if (!root.isDir() || !root.isReadable())
        return false;
    // Hidden folders hold application data, not books, unless the host asks
    // for them. Skipped folders are never entered, apart from the way to a
    // kept folder inside them, so a large cache costs no listing. Symbolic
    // links are not followed, so a link back up the tree cannot repeat the walk.
    auto filters =
            QDir::Files | QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    if (options.hiddenFolders)
        filters |= QDir::Hidden;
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
                // Enter a skipped folder only on the way to a kept one.
                for (const auto &kept : options.kept)
                    if (kept.startsWith(path + '/') && QFileInfo(kept).isDir()
                        && !pending.contains(kept))
                        pending.append(kept);
                continue;
            }
            if (info.fileName().startsWith('.'))
                continue;
            const bool book = isBookName(info.fileName())
                    || (options.unnamedBooks && info.suffix().isEmpty() && isEpubFile(path));
            if (!book || (options.excluded && options.excluded(path)))
                continue;
            files.append({ path, folder.key, info.fileName(), info.size(),
                           info.lastModified().toMSecsSinceEpoch() });
        }
    }
    return !cancelled.load();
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
            const auto metadata = device ? readBookMetadata(*device) : BookMetadata{};
            book.hidden = metadata.result != BookMetadata::Result::Ok;
            if (entry.folder.isEmpty() && book.hidden)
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
