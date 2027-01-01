#pragma once
#include "scanner.h"
#include "storage/record_writer.h"
#include <QSet>
#include <QTimer>
#include <QThreadPool>
#include <atomic>
#include <utility>

namespace kobalt {
struct BookInspection;
}

namespace kobalt::library {
// The library a host shows: its index file, the cover folder and the scanner.
// Every change saves the index shortly afterwards and calls `changed`.
class Store final : public QObject
{
public:
    Store(QString directory, std::shared_ptr<Source> source, QObject *parent = nullptr);
    ~Store() override;

    // Configure before a view takes its index reference. The scan chooses
    // the preferred subfolder if it contains at least one readable book.
    void setFixedFolder(const Folder &root, const QString &preferred);

    // The device catalogue is a view over the normal shelf. It owns its
    // books, covers and progress, including when a file also exists locally.
    void setHostCatalogue(Scanner::Catalogue catalogue)
    {
        scanner.catalogue = std::move(catalogue);
    }

    const Index &index() const { return fixed ? *fixed : data; }

    // My Books can open a local document before the visible shelf is populated.
    bool localBookFinished(const QString &key) const
    {
        const auto book = data.books.constFind(key);
        return book != data.books.cend() && book->status() == Status::Finished;
    }

    // restrictedFolder is also a privacy barrier while the scanner decides
    // which shelf to show. It isn't a write destination until selected.
    bool fixedFolderSelected() const { return folderSelected; }

    quint64 indexRevision() const { return revision; }

    QString coverPath(const QString &name) const;
    // Check the host source without blocking the menu. A single target is
    // rechecked when selected and again after the old reader has drained.
    using CheckedBooks = QVector<QPair<QString, QImage>>;
    using Checked = std::function<void(const CheckedBooks &, bool cacheable)>;
    void checkRecentBooks(const QString &currentKey, const QString &target, int capacity,
                          Checked done);
    void cancelRecentBooks();
    void removeFromRecent(const QString &key);

    // A book launched by a firmware library can use its own history. Both callbacks
    // run serially on the recent-books worker, without importing into the Library.
    struct RecentSource
    {
        std::function<CheckedBooks(Index &, const QString &, const QString &, int,
                                   const std::atomic_bool &)>
                load;
        std::function<void(const Book &)> dismiss;
    };

    void setRecentSource(RecentSource source);

    // Firmware history can change while the reader is in the background.
    void nativeRecentBooksChanged()
    {
        if (native.load)
            ++revision;
    }

    const Index &recentIndex() const { return native.load ? offered : index(); }

    // The profile directory the index is kept in.
    const QString &profileDirectory() const { return directory; }

    bool scanning() const;

    bool available() const { return ready; }

    // Books read since the current scan started.
    int found() const { return readCount; }

    // Lists every folder and reads new and changed books.
    void scan(bool onOpen = false);
    // Stops a running scan and keeps the books it already read. Waits for
    // the scan thread, so call it only where no input can arrive.
    void finishScan();
    void addFolder(const Folder &folder);
    void addFolders(const QVector<Folder> &folders);
    void removeFolder(const QString &key);
    // Adds a local file opened on its own. A direct importer can request
    // the failed EPUB inspection to explain a rejection.
    // An importer can still cancel while metadata is being read. Claim its
    // copy only after validation, before publishing the entry.
    bool addBook(const QString &path, const QString &sourceName = {},
                 const std::function<bool()> &accept = {}, BookInspection *failure = nullptr);
    void removeBook(const QString &key);
    void setMark(const QString &key, Book::Mark mark);
    void setOpened(const QString &key);
    void setProgress(const QString &key, int percent, bool finished);
    void setSettings(const Settings &settings);
    void save();
    void profileReset();
    // Scan progress can wait for the next redraw. A removal, shelf switch or
    // user edit must replace the visible rows before the next tap.
    enum class Change { Scan, Books, Settings };
    std::function<void(Change)> changed;
    // Share a new book's decoded shelf thumbnail before the host opens it.
    std::function<void(const Book &, const QImage &)> coverAdded;

private:
    QString directory, coverDirectory;
    Index data;
    // Keep out-of-scope books in the catalogue with their original marks,
    // progress and covers. Only the active shelf is exposed to the UI.
    std::unique_ptr<Index> fixed;

    // My Books can open and close a document before the scanner delivers its row.
    struct PendingOpen
    {
        qint64 opened = 0;
        int percent = 0;
        bool finished = false;
    };

    QHash<QString, PendingOpen> pendingOpens;
    QHash<QString, QString> hostCovers;
    QString preferredFolder;
    bool folderSelected = false;
    bool inScope(const QString &key) const;
    bool canEdit(const QString &key) const;
    QSet<QString> editedBooks, removedFolders;
    QHash<QString, quint64> obsoleteCovers;
    // A replacement write includes every edit since the last successful commit.
    QHash<QString, quint64> dirtyBooks;
    quint64 revision = 0, folderRevision = 0, settingsRevision = 0;
    std::atomic<quint64> savedRevision{ 0 };
    Scanner scanner;
    RecentSource native;
    Index offered;
    QThreadPool recentChecks;
    std::shared_ptr<std::atomic_bool> cancelled;
    QTimer saving;
    storage::RecordWriter writer;
    int readCount = 0;
    bool rescan = false;
    bool ready = false;
    void touchBook(const QString &key, Change change = Change::Books);
    void touch(Change change = Change::Books);
    void queueSave();
    void restoreRecent(const QString &key);
    void retireCover(const QString &name);
};

// The reading position the reader saved for a book, as a percentage, and
// whether the reader saved it as finished.
struct SavedProgress
{
    int percent = 0;
    bool finished = false;
};

SavedProgress savedProgress(const QJsonObject &state);
} // namespace kobalt::library
