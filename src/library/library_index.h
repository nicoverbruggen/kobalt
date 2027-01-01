#pragma once
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

class QSqlQuery;

namespace kobalt::library {
// A folder the user added. Its key is what the host source understands: a
// local path on the desktop, a granted document tree on Android.
struct Folder
{
    QString key, label;
};

// A file as a source lists it, before its contents are read.
struct Entry
{
    QString key, folder, name;
    qint64 size = 0, modified = 0;
};
enum class Status { New, Reading, Finished };
// Home shows only the books in progress; List and Grid show every book.
enum class View { List, Grid, Home };
enum class Sort { Opened, Added, Title, Author, Series };
// The cover grid's target cover width.
enum class CoverSize { Small, Medium, Large };

struct Book
{
    // `key` identifies the file for its source. `folder` is empty for a book
    // opened on its own, which stays in the library until it is removed.
    QString key, folder, name, title, author, cover, series;
    double seriesIndex = 0;
    qint64 size = 0, modified = 0, added = 0, opened = 0;
    // The metadataVersion that read this book.
    int metadata = 0;
    int percent = 0;
    // The reader saved a finished position. The library's own choice wins.
    bool finished = false;
    // Unread lasts until the book is opened again.
    enum class Mark { None, Finished, Unread };
    Mark mark = Mark::None;
    // Protected and unreadable files stay in the index so a quick check does
    // not read them again, but the library does not show them.
    bool hidden = false;
    // A native catalogue owns this opening. Recheck membership on every
    // scan, including cached scans. Never persist the association.
    QString nativeId{}, nativeImageId{};
    // A book opened on its own whose file was gone at the last scan, for example
    // on a USB stick that is not connected. Checked on every scan, never saved.
    bool unavailable = false;
    QJsonObject information{};
    bool needsMetadata() const;
    QString displayTitle() const;
    QString titleText() const;
    QString authorText() const;
    Status status() const;
    const char *storedMark() const;
    static Book fromJson(const QJsonObject &value);
    static Book fromDatabaseRow(const QSqlQuery &row);

private:
    static qint64 storedInteger(double value);
    void normalizeStoredFields(const QString &storedMark);
};

struct Settings
{
    View view = View::Grid;
    Sort sort = Sort::Opened;
    CoverSize coverSize = CoverSize::Medium;
    bool hideFinished = false;
    bool checkAtStart = true;
    // Native books can reopen outside Kobalt. Remember the opening we hid.
    // Local books use zero and clear the dismissal in Store::setOpened.
    QMap<QString, qint64> dismissedRecent;
    QJsonObject json() const;
    static Settings fromJson(const QJsonObject &options);
};

// One Store save. Book changes and removals are keyed by source.
struct CatalogueChanges
{
    QMap<QString, Book> books;
    QStringList removedBooks;
    QVector<Folder> folders;
    Settings settings;
    bool foldersChanged = false, settingsChanged = false;
    bool saveDatabase(const QString &directory) const;
};

class Index
{
public:
    // The active Library can show only a subtree of a device. This is
    // resolved on each scan and is never part of the stored catalogue.
    QString restrictedFolder;
    QVector<Folder> folders;
    QMap<QString, Book> books;
    Settings settings;

    bool restore(const QJsonObject &legacy);
    bool loadDatabase(const QString &directory);
    bool saveDatabase(const QString &directory) const;
    bool hasFolder(const QString &key) const;
    // Adds or relabels a folder. Returns false when it was already present.
    bool addFolder(const Folder &folder);
    // Removes the folder and its books. Books that another folder contains move
    // to that folder. Returns the cover file names of the removed books.
    QStringList removeFolder(const QString &key, QStringList *changedBooks = nullptr);
    // Removes one book. Returns its cover file name, if any.
    QString removeBook(const QString &key);
    // Transient host entries that can only open in the system reader.
    // Keep them out of the shelf, local scanner and persisted catalogue.
    QMap<QString, Book> recentOnly;
    const Book *recentBook(const QString &key) const;
    int visibleCount() const;
    // Hides a book from Recent until it is opened again.
    void dismissRecent(const QString &key, qint64 opened = 0);
    bool isRecent(const Book &book) const;
    QVector<const Book *> recentBooks(const QString &currentKey, int capacity,
                                      const std::function<bool(const Book &)> &available) const;

    // Compares a folder's current listing with the index. Unchanged books keep
    // their metadata, new or changed files and books read by an older
    // metadata version must be read, and books whose file is gone leave the
    // library.
    struct Plan
    {
        QVector<Entry> read;
        QStringList removed;
    };

    Plan plan(const QString &folder, const QVector<Entry> &files,
              const QString &subtree = {}) const;
};
} // namespace kobalt::library
