#pragma once
#include <QFileDevice>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>
class QSqlDatabase;

namespace kobalt::storage {
// Hosts choose the directories. Filenames and identity hashing are shared so
// changing a host or edition does not move an existing book's saved state.
struct Paths
{
    QString directory{};
    QString startup{}, active{}, stateReport{}, sessionReport{};
    QString bookPrefix{};
    QString preferencesFile = QStringLiteral("reader-settings.json");
    QString preferences() const;
    QString syncAccount() const;
    QString readingSpeed() const;
    QString annotations() const;
    QString customPins() const;
    QString database() const;
    QString sleepScreen() const;
    // Finished preview tiles, such as the All presets grid's. Disposable.
    QString previews() const;
    // Parsed books, owned by CREngine. It deletes any other file it finds there.
    QString documentCache() const;
    QString bookState(const QString &identity) const;
};

// Writes `bytes` through a temporary file, so a failed write keeps the old
// file. Marks the write as blocking `operation` and reports running out of
// file descriptors. Nonzero `permissions` apply to the new file.
bool writeFileAtomically(const QString &path, const QByteArray &bytes, const char *operation,
                         QFileDevice::Permissions permissions = {});
bool writeJson(const QString &path, const QJsonObject &object);

class RecordWriter;
void postJson(RecordWriter &writer, const QString &path, const QJsonObject &object);

enum class ReadStatus { Ok, Missing, Unreadable, TooLarge, Invalid, Unsupported, DatabaseError };

struct JsonRead
{
    QJsonObject object;
    ReadStatus status = ReadStatus::Missing;
};

// Ordinary state files are small. A larger file is refused, not parsed.
inline constexpr qint64 maxJsonBytes = 16384;
// The settings file also holds the text presets, so it can be larger.
inline constexpr qint64 maxSettingsBytes = 128 * 1024;
inline constexpr int basicSyncAccountSchema = 2;
// Invalid covers bad JSON and a top level that is not an object.
JsonRead parseJsonObject(QByteArray bytes);
JsonRead readJsonFile(const QString &path, qint64 maxBytes = maxJsonBytes);
const char *readStatusName(ReadStatus status);
// The object, or an empty one after any failure. Use readJsonFile when a
// damaged file must be told apart from a missing one.
QJsonObject readJson(const QString &path);
// Durable profile records. Legacy JSON is imported once and then archived.
// Each record is one bounded, versioned JSON object in SQLite.
JsonRead readRecord(const QString &directory, const QString &name, const QString &legacy,
                    qint64 maxBytes = maxJsonBytes);
bool writeRecord(const QString &directory, const QString &name, const QString &legacy,
                 const QJsonObject &value, qint64 maxBytes = maxJsonBytes);
JsonRead readBookState(const Paths &, const QString &identity, const QString &legacy = {});
// Drop optional fields if the checkpoint exceeds the book record limit.
void trimBookState(QJsonObject &checkpoint);
// Reads the record of a book that is being opened. A file without a record can
// be a moved or copied one: it then starts with a copy of the last read record
// of the same content. This looks through every record, so stay off the main thread.
JsonRead readOpeningBookState(const Paths &, const QString &identity,
                              const QByteArray &fingerprint);
// Match a pre-content-key checkpoint using the old name and the inspected bytes.
JsonRead recoverDocumentState(const Paths &, const QString &identity, const QByteArray &fingerprint,
                              JsonRead stored, const QStringList &extensions,
                              const std::function<QByteArray(const QString &)> &legacyDigest,
                              bool literalPaths);
bool writeBookState(const Paths &, const QString &identity, const QJsonObject &,
                    const QString &legacy = {});
// Reading checkpoints preserve the stored dictionary choice, even when a
// snapshot was taken before that choice was saved.
bool writeBookCheckpoint(const Paths &, const QString &identity, const QJsonObject &,
                         const QString &legacy = {});
// Update only the dictionary field if a book already has saved state. On the
// first save, the supplied checkpoint establishes the book's initial state.
bool writeBookDictionaryChoice(const Paths &, const QString &identity, const QJsonObject &,
                               const QString &legacy = {});
// Commit one immutable reading snapshot. Roll back all members and legacy
// imports together if any member fails.
bool writeReadingActivity(const Paths &, const QString &identity, const QJsonObject &book,
                          const QJsonObject &speed,
                          const std::function<bool(QSqlDatabase &)> &history,
                          const QString &legacy = {});
// Normalize the current settings without writing a migration or waiting for the writer.
JsonRead readPreferencesOnly(const QString &path);
JsonRead readPreferences(const QString &path);
bool writePreferences(const QString &path, const QJsonObject &);
// Apply only the fields changed between these two snapshots, including removals.
// The profile writer reads the latest file and commits the edit as one operation.
bool updatePreferences(const QString &path, const QJsonObject &before, const QJsonObject &after);

// What profile preparation did with saved data it could not use.
struct ProfileRecovery
{
    // Moved into backups/ and replaced: settings by the defaults, the sync
    // account and the database by none.
    bool settings = false, syncAccount = false, database = false;
    // The backups, relative to the profile directory.
    QStringList backups;
    // A failed backup disables this profile until restart.
    enum class Problem { None, Storage, Backup, FreshDatabase, Write } problem = Problem::None;
    // Files from an early beta that could not be imported. They stay in place.
    QStringList skipped;
    // Reading data was skipped, and the reader has not been told before.
    bool importFailed = false;

    bool failed() const { return problem != Problem::None; }

    bool recovered() const { return settings || syncAccount || database; }

    bool needsNotice() const { return recovered() || importFailed; }
};

// Kobo opening worker only. A failed migration leaves cache use disabled.
bool prepareDocumentCache(const Paths &, const std::function<bool()> &cancelled);

// Set after a failed database backup. A USB remount must not clear it.
bool profileDisabled(const QString &directory);
// Back up unusable data before opening a fresh profile. Retain failed imports.
bool prepareProfile(const Paths &, ProfileRecovery *recovery = nullptr);
void archiveImportedSource(const QString &directory, const QString &source);
} // namespace kobalt::storage
