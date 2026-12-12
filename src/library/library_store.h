#pragma once
#include "scanner.h"
#include "storage/record_writer.h"
#include <QSet>
#include <QTimer>
#include <atomic>

namespace kobalt::library {
// The library a host shows: its index file, the cover folder and the scanner.
// Every change saves the index shortly afterwards and calls `changed`.
class Store final : public QObject
{
public:
    Store(QString directory, std::shared_ptr<Source> source, QObject *parent = nullptr);
    ~Store() override;

    const Index &index() const { return data; }

    QString coverPath(const QString &name) const;

    // The profile directory the index is kept in.
    const QString &profileDirectory() const { return directory; }

    bool scanning() const;

    bool available() const { return ready; }

    // Books read since the current scan started.
    int found() const { return readCount; }

    // Lists every folder and reads new and changed books.
    void scan();
    // Stops a running scan and keeps the books it already read. Waits for
    // the scan thread, so call it only where no input can arrive.
    void finishScan();
    void addFolder(const Folder &folder);
    void addFolders(const QVector<Folder> &folders);
    void removeFolder(const QString &key);
    // Adds a local file opened on its own. Returns false for a file that is
    // not an unprotected EPUB.
    bool addBook(const QString &path);
    void removeBook(const QString &key);
    void setMark(const QString &key, Book::Mark mark);
    void setOpened(const QString &key);
    void setProgress(const QString &key, int percent, bool finished);
    void setSettings(const Settings &settings);
    void save();
    std::function<void()> changed;
    // Share a new book's decoded shelf thumbnail before the host opens it.
    std::function<void(const Book &, const QImage &)> coverAdded;

private:
    QString directory, coverDirectory;
    Index data;
    QSet<QString> editedBooks, removedFolders;
    QHash<QString, quint64> obsoleteCovers;
    // A replacement write includes every edit since the last successful commit.
    QHash<QString, quint64> dirtyBooks;
    quint64 revision = 0, folderRevision = 0, settingsRevision = 0;
    std::atomic<quint64> savedRevision{ 0 };
    Scanner scanner;
    QTimer saving;
    storage::RecordWriter writer;
    int readCount = 0;
    bool rescan = false;
    bool ready = false;
    void touchBook(const QString &key);
    void touch();
    void queueSave();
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
