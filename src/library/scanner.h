#pragma once
#include "library_index.h"
#include <QIODevice>
#include <QImage>
#include <QObject>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt::library {
// A host's access to its folders. Both calls run on the scan thread.
class Source
{
public:
    virtual ~Source() = default;
    // Lists the EPUB files below the folder, including subfolders. Returns
    // false when the folder cannot be read, so its books are kept.
    virtual bool list(const Folder &folder, QVector<Entry> &files,
                      const std::atomic<bool> &cancelled) = 0;
    virtual std::unique_ptr<QIODevice> open(const Entry &entry) = 0;
};

// Lists files on the desktop, where a folder key is a local path.
class LocalSource final : public Source
{
public:
    struct Options
    {
        // Also walk hidden folders, such as Kobo's .kobo/kepub with
        // downloaded store books. By default they hold application data.
        bool hiddenFolders = false;
        // Accept a file without an extension when its content is an EPUB,
        // as store books are saved on Kobo.
        bool unnamedBooks = false;
        // Absolute folders to leave out, and folders inside them to walk anyway.
        QStringList skipped, kept;
        // Leaves out a file. Runs on the scan thread, so it may read storage.
        std::function<bool(const QString &path)> excluded;
    };

    LocalSource() = default;

    explicit LocalSource(Options options) : options(std::move(options)) { }

    bool list(const Folder &folder, QVector<Entry> &files,
              const std::atomic<bool> &cancelled) override;
    std::unique_ptr<QIODevice> open(const Entry &entry) override;

private:
    Options options;
    bool skippedFolder(const QString &directory) const;
};

bool isBookName(const QString &name);
// An EPUB container: a ZIP whose first entry is the stored mimetype
// application/epub+zip. Reads only the first local file header.
bool isEpubFile(const QString &path);
// Each replacement has its own file until the new catalogue has been saved.
QString saveCover(const QString &directory, const QImage &cover);

// Scans on its own thread and reports on the thread that owns it. Results
// arrive in order: each folder's listing, then the books read from it.
class Scanner final : public QObject
{
public:
    Scanner(std::shared_ptr<Source> source, QString coverDirectory, QObject *parent = nullptr);
    ~Scanner() override;
    // `index` is a snapshot: it only decides which files need reading.
    void start(const Index &index, QVector<Folder> folders, QStringList singles = {});
    // Stops the worker and delivers completed reads before the owner saves on close.
    void finish();

    bool running() const { return worker != nullptr; }

    // A folder was listed. Books under `removed` are gone from it.
    std::function<void(const QString &folder, const QStringList &removed)> listed;
    // A new or changed file was read. Library state such as the opened date
    // is not set; the owner keeps its own.
    std::function<void(const Book &book)> read;
    std::function<void()> finished;

private:
    std::shared_ptr<Source> source;
    QString covers;
    QThread *worker = nullptr;
    std::shared_ptr<std::atomic<bool>> cancelled;
};
} // namespace kobalt::library
