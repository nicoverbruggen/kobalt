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
// A host's access to its folders. Scans and availability checks run on workers.
class Source
{
public:
    virtual ~Source() = default;
    // Lists the EPUB files below the folder, including subfolders. Returns
    // false when the folder cannot be read, so its books are kept.
    virtual bool list(const Folder &folder, QVector<Entry> &files,
                      const std::atomic<bool> &cancelled) = 0;

    // A removable folder can disappear between listing and reading metadata.
    virtual bool available(const QString &) const { return true; }

    // Providers override this for granted documents. It can run during a scan.
    virtual bool canRead(const Book &book);
    virtual std::unique_ptr<QIODevice> open(const Entry &entry) = 0;
};

// Lists files on the desktop, where a folder key is a local path.
class LocalSource final : public Source
{
public:
    struct Options
    {
        // Leaves out a file. Runs on the scan thread, so it may read storage.
        std::function<bool(const QString &path)> excluded;
        // An empty mount point must not count as an empty collection.
        QString removableRoot;
    };

    LocalSource() = default;

    explicit LocalSource(Options options) : options(std::move(options)) { }

    bool list(const Folder &folder, QVector<Entry> &files,
              const std::atomic<bool> &cancelled) override;
    bool available(const QString &folder) const override;
    std::unique_ptr<QIODevice> open(const Entry &entry) override;

private:
    Options options;
};

bool isBookName(const QString &name);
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
    void start(const Index &index, QVector<Folder> folders, QStringList singles = {},
               QString preferred = {}, bool useCache = false);

    struct HostBook
    {
        Book book;
        QString coverPath;
        // Native provider callbacks can only inspect metadata on the UI thread.
        std::function<bool()> supported;
        bool allowSystemReader = false;
    };

    using Catalogue = std::function<QVector<HostBook>(const std::atomic_bool &)>;
    Catalogue catalogue;
    // For a fixed local Library, choose its visible folder before reporting
    // removals or new books. An empty path means the normal root.
    std::function<void(const QString &, const QVector<HostBook> &)> selected;
    // Stops the worker and delivers completed reads before the owner saves on close.
    void finish();

    bool running() const { return worker != nullptr; }

    std::shared_ptr<Source> bookSource() const { return source; }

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
