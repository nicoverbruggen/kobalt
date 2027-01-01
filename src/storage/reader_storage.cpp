#include "reader_storage.h"
#include "record_writer.h"
#include "support/main_thread.h"
#include "annotation_database.h"
#include "profile_database.h"
#include "profile_connection.h"
#include <QSet>
#include "preview_store.h"
#include "bookmark_store.h"
#include "settings/preferences.h"
#include "model/native_progress.h"
#include "model/sleep_settings.h"
#include "support/diagnostics.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#include <QRegularExpression>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QThread>
#include <QUrl>
#include <QCryptographicHash>
#include <cmath>
#include <cerrno>
#include <dirent.h>
#include <mutex>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

namespace kobalt::storage {
namespace {
QString child(const QString &directory, const QString &name)
{
    return directory.isEmpty() ? QString() : directory + '/' + name;
}
} // namespace

QString Paths::preferences() const
{
    return child(directory, preferencesFile);
}

QString Paths::syncAccount() const
{
    return child(directory, "kosync.json");
}

QString Paths::readingSpeed() const
{
    return child(directory, "reading-speed.json");
}

QString Paths::annotations() const
{
    return child(directory, "annotations");
}

QString Paths::customPins() const
{
    return child(directory, "custom-pins");
}

QString Paths::database() const
{
    return child(directory, "kobalt.sqlite");
}

QString Paths::sleepScreen() const
{
    return child(directory, "cache/sleep-screen.png");
}

QString Paths::previews() const
{
    return child(directory, "cache/previews");
}

QString Paths::documentCache() const
{
    return child(directory, ".cache");
}

namespace {
// Do not follow links in the retired trees. Keep enumeration and removal
// relative to an open directory, even if a name is replaced mid-cleanup.
bool removeCacheEntry(int parent, const char *name, bool cacheRoot,
                      const std::function<bool()> &cancelled)
{
    if (cancelled())
        return false;
    struct stat info;
    if (::fstatat(parent, name, &info, AT_SYMLINK_NOFOLLOW) < 0)
        return errno == ENOENT;
    if (!S_ISDIR(info.st_mode))
        return (!cacheRoot || S_ISLNK(info.st_mode)) && ::unlinkat(parent, name, 0) == 0;
    const int fd = ::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return false;
    auto *directory = ::fdopendir(fd);
    if (!directory) {
        ::close(fd);
        return false;
    }
    bool ok = true;
    while (ok) {
        errno = 0;
        const auto *entry = ::readdir(directory);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (qstrcmp(entry->d_name, ".") != 0 && qstrcmp(entry->d_name, "..") != 0)
            ok = removeCacheEntry(fd, entry->d_name, false, cancelled);
    }
    ::closedir(directory);
    return ok && !cancelled() && ::unlinkat(parent, name, AT_REMOVEDIR) == 0;
}
} // namespace

bool prepareDocumentCache(const Paths &paths, const std::function<bool()> &cancelled)
{
    mainthread::BlockingOperation blockingOperation("document-cache-migration");
    if (paths.directory.isEmpty() || cancelled())
        return false;
    const int profile = ::open(QFile::encodeName(paths.directory).constData(),
                               O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (profile < 0)
        return false;

    struct Close
    {
        int fd;

        ~Close() { ::close(fd); }
    } close{ profile };

    // Keep the marker outside the parsed cache so eviction cannot reset the
    // migration. The engine has not been given the new path until this returns.
    constexpr auto marker = ".blaze-cache-v1";
    struct stat info;
    const bool initialized = ::fstatat(profile, marker, &info, AT_SYMLINK_NOFOLLOW) == 0;
    if (initialized ? !S_ISREG(info.st_mode) || info.st_size != 0 : errno != ENOENT)
        return false;
    if (!removeCacheEntry(profile, ".cache-blaze", true, cancelled))
        return false;
    if (initialized) {
        const bool exists = ::fstatat(profile, ".cache", &info, AT_SYMLINK_NOFOLLOW) == 0;
        const bool usable = exists ? S_ISDIR(info.st_mode) : errno == ENOENT;
        return usable && !cancelled();
    }
    if (!removeCacheEntry(profile, ".cache", true, cancelled) || cancelled()
        || ::fsync(profile) != 0 || cancelled())
        return false;

    const int initializedFile =
            ::openat(profile, marker, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (initializedFile < 0)
        return false;
    const bool committed = ::fsync(initializedFile) == 0;
    ::close(initializedFile);
    if (committed && ::fsync(profile) == 0)
        return !cancelled();
    ::unlinkat(profile, marker, 0);
    return false;
}

QString Paths::bookState(const QString &identity) const
{
    return child(directory,
                 bookPrefix
                         + QString::fromLatin1(QCryptographicHash::hash(identity.toUtf8(),
                                                                        QCryptographicHash::Sha256)
                                                       .toHex())
                         + ".json");
}

bool writeFileAtomically(const QString &path, const QByteArray &bytes, const char *operation,
                         QFileDevice::Permissions permissions)
{
    mainthread::BlockingOperation blockingOperation(operation);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        reportDescriptorExhaustion(operation);
        return false;
    }
    if (permissions)
        file.setPermissions(permissions);
    return file.write(bytes) == bytes.size() && file.commit();
}

bool writeJson(const QString &path, const QJsonObject &object)
{
    return writeFileAtomically(path, QJsonDocument(object).toJson(), "json-write");
}

void postJson(RecordWriter &writer, const QString &path, const QJsonObject &object)
{
    writer.post([path, object] { return writeJson(path, object); }, {});
}

JsonRead parseJsonObject(QByteArray bytes)
{
    // Qt can consume a literal FEFF at the start of a JSON string as a UTF-8
    // header. Its JSON escape denotes the same character and survives decoding.
    bytes.replace("\"\xef\xbb\xbf", "\"\\ufeff");
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject())
        return { {}, ReadStatus::Invalid };
    return { document.object(), ReadStatus::Ok };
}

JsonRead readJsonFile(const QString &path, qint64 maxBytes)
{
    QFile file(path);
    // Open before asking whether the file exists. While another thread saves
    // it, exists() can return false on macOS, but opening it still works.
    if (!file.open(QIODevice::ReadOnly)) {
        const int error = errno;
        if (!file.exists())
            return { {}, ReadStatus::Missing };
        reportDescriptorExhaustion("json-read", error);
        return { {}, ReadStatus::Unreadable };
    }
    maxBytes = qMax<qint64>(0, maxBytes);
    if (file.size() > maxBytes)
        return { {}, ReadStatus::TooLarge };
    // The file can grow after size() is checked. Read in chunks and stop one
    // byte past the limit, so a large limit never reserves a large buffer.
    QByteArray bytes;
    for (;;) {
        const qint64 left = maxBytes - bytes.size();
        const auto chunk = file.read(qMin<qint64>(left, 64 * 1024 - 1) + 1);
        if (chunk.isEmpty())
            break;
        bytes += chunk;
        if (bytes.size() > maxBytes)
            return { {}, ReadStatus::TooLarge };
    }
    if (file.error() != QFileDevice::NoError)
        return { {}, ReadStatus::Unreadable };
    return parseJsonObject(bytes);
}

const char *readStatusName(ReadStatus status)
{
    switch (status) {
    case ReadStatus::Ok:
        return "ok";
    case ReadStatus::Missing:
        return "missing";
    case ReadStatus::Unreadable:
        return "unreadable";
    case ReadStatus::TooLarge:
        return "too-large";
    case ReadStatus::Invalid:
        return "invalid";
    case ReadStatus::Unsupported:
        return "unsupported";
    case ReadStatus::DatabaseError:
        return "database-error";
    }
    return "unknown";
}

QJsonObject readJson(const QString &path)
{
    return readJsonFile(path).object;
}

namespace {
bool putDocument(QSqlDatabase &db, const QString &name, const QJsonObject &object, bool exists)
{
    const bool book = name.startsWith("book:");
    const QString table = book ? "book_state" : "profile_state";
    const QString column = book ? "identity" : "name";
    const auto key = book ? name.mid(5) : name;
    QSqlQuery query(db);
    const auto sql = exists
            ? "UPDATE " + table + " SET payload=CAST(? AS TEXT),revision=revision+1 WHERE " + column
                    + "=CAST(? AS TEXT)"
            : "INSERT INTO " + table + "(payload," + column
                    + ",format) VALUES(CAST(? AS TEXT),CAST(? AS TEXT),1)";
    if (!query.prepare(sql))
        return false;
    query.addBindValue(QJsonDocument(object).toJson(QJsonDocument::Compact));
    query.addBindValue(key.toUtf8());
    return query.exec() && query.numRowsAffected() == 1;
}

// Archiving follows commit. If it is interrupted, the import ledger still
// prevents the source from overwriting newer database data on the next run.
void archiveSource(const QString &directory, const QString &source, const QByteArray &digest)
{
    if (source.isEmpty() || digest.isEmpty())
        return;
    const QFileInfo info(source);
    if (info.isSymLink() || info.absolutePath() != QDir(directory).absolutePath())
        return;
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly))
        return;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || hash.result() != digest)
        return;
    file.close();
    const auto backup = directory + "/migration-backup";
    if (!QDir().mkpath(backup))
        return;
    const auto destination = backup + '/' + info.fileName();
    if (!QFileInfo::exists(destination))
        QFile::rename(source, destination);
    else {
        QFile previous(destination);
        QCryptographicHash archived(QCryptographicHash::Sha256);
        if (previous.open(QIODevice::ReadOnly) && archived.addData(&previous)
            && archived.result() == digest)
            QFile::remove(source);
    }
}

enum class BookStateEdit { Replace, KeepDictionary, DictionaryChoice };

bool recordTransaction(const QString &directory, const QString &name, const QString &legacy,
                       qint64 maxBytes, JsonRead *read, const QJsonObject *replacement,
                       QSqlDatabase *database = nullptr,
                       BookStateEdit edit = BookStateEdit::Replace)
{
    if (directory.isEmpty() || name.isEmpty() || maxBytes < 0) {
        read->status = ReadStatus::Invalid;
        return false;
    }
    QByteArray importedDigest;
    const auto operation = [&](QSqlDatabase &db) {
        const bool book = name.startsWith("book:");
        const QString table = book ? "book_state" : "profile_state";
        const QString column = book ? "identity" : "name";
        const auto key = book ? name.mid(5) : name;
        if (key.isEmpty())
            return false;
        QSqlQuery query(db);
        // Bound the payload in SQL before copying it into the process.
        if (!query.prepare(
                    "SELECT format,length(CAST(payload AS BLOB)),CASE WHEN length(CAST(payload AS BLOB))<=? "
                    "THEN CAST(payload AS BLOB) END FROM "
                    + table + " WHERE " + column + "=CAST(? AS TEXT)"))
            return false;
        query.addBindValue(maxBytes);
        query.addBindValue(key.toUtf8());
        if (!query.exec())
            return false;
        bool exists = query.next();
        QJsonObject object;
        if (exists) {
            if (query.value(0).toDouble() != 1) {
                read->status = ReadStatus::Unsupported;
                return false;
            }
            if (query.value(1).toLongLong() > maxBytes) {
                read->status = ReadStatus::TooLarge;
                return false;
            }
            const auto parsed = parseJsonObject(query.value(2).toByteArray());
            if (parsed.status != ReadStatus::Ok) {
                read->status = parsed.status;
                return false;
            }
            object = parsed.object;
            if (object.contains("schema") && object.value("schema").toDouble(-1) != 1) {
                read->status = ReadStatus::Unsupported;
                return false;
            }
            if (book && object.value("book").toString() != key) {
                read->status = ReadStatus::Invalid;
                return false;
            }
            query.finish();
            if (!query.prepare(
                        "SELECT CAST(digest AS BLOB) FROM imports WHERE source=? AND record=?"))
                return false;
            query.addBindValue(legacy);
            query.addBindValue(name);
            if (!query.exec())
                return false;
            if (query.next())
                importedDigest = query.value(0).toByteArray();
        } else if (!legacy.isEmpty()) {
            *read = readJsonFile(legacy, maxBytes);
            if (read->status != ReadStatus::Missing && read->status != ReadStatus::Ok)
                return false;
            object = read->object;
            if (read->status == ReadStatus::Ok && name.startsWith("book:")
                && object.value("book").toString() != name.mid(5)) {
                read->status = ReadStatus::Invalid;
                return false;
            }
            if (object.contains("schema") && object.value("schema").toDouble(-1) != 1) {
                read->status = ReadStatus::Unsupported;
                return false;
            }
            if (read->status == ReadStatus::Ok) {
                QFile source(legacy);
                if (!source.open(QIODevice::ReadOnly))
                    return false;
                const auto bytes = source.read(maxBytes + 1);
                if (bytes.size() > maxBytes)
                    return false;
                const auto checked = parseJsonObject(bytes);
                if (checked.status != ReadStatus::Ok || checked.object != object)
                    return false;
                importedDigest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
                if (!putDocument(db, name, object, false))
                    return false;
                exists = true;
                if (!query.prepare("INSERT INTO imports(source,digest,record) VALUES(?,?,?)"))
                    return false;
                query.addBindValue(legacy);
                query.addBindValue(importedDigest);
                query.addBindValue(name);
                if (!query.exec())
                    return false;
            }
        }
        if (replacement) {
            auto reset = object;
            const bool keepExisting =
                    exists && edit != BookStateEdit::Replace
                    && !resetNativeUnread(
                            reset,
                            ReadingProgress::fromJson(
                                    replacement->value("nickel_progress").toObject()));
            // An explicit unread reset replaces the old record. A dictionary
            // selection after that reset can establish the first new checkpoint.
            auto next =
                    edit == BookStateEdit::DictionaryChoice && keepExisting ? object : *replacement;
            if (keepExisting) {
                const auto &source = edit == BookStateEdit::KeepDictionary ? object : *replacement;
                const auto choice = source.value("dictionary_id");
                if (choice != next.value("dictionary_id")) {
                    if (choice.isUndefined())
                        next.remove("dictionary_id");
                    else
                        next["dictionary_id"] = choice;
                    // The stored choice and the incoming checkpoint can each fit
                    // on their own, but together exceed the record limit.
                    trimBookState(next);
                    if (QJsonDocument(next).toJson(QJsonDocument::Compact).size() > maxBytes)
                        return false;
                }
            }
            if ((!exists || next != object) && !putDocument(db, name, next, exists))
                return false;
            object = std::move(next);
        }
        read->object = std::move(object);
        read->status = exists || replacement || !importedDigest.isEmpty() ? ReadStatus::Ok
                                                                          : ReadStatus::Missing;
        return true;
    };
    const bool ok =
            database ? operation(*database) : storage::profileTransaction(directory, operation);
    if (ok && !database)
        archiveSource(directory, legacy, importedDigest);
    if (!ok) {
        read->object = {};
        if (read->status == ReadStatus::Ok || read->status == ReadStatus::Missing)
            read->status = ReadStatus::DatabaseError;
    }
    return ok;
}
} // namespace

JsonRead readRecord(const QString &directory, const QString &name, const QString &legacy,
                    qint64 maxBytes)
{
    JsonRead result;
    recordTransaction(directory, name, legacy, maxBytes, &result, nullptr);
    return result;
}

void archiveImportedSource(const QString &directory, const QString &source)
{
    QByteArray digest;
    const bool ok = storage::profileTransaction(directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        if (!query.prepare("SELECT digest FROM imports WHERE source=?"))
            return false;
        query.addBindValue(source);
        if (!query.exec())
            return false;
        if (query.next())
            digest = query.value(0).toByteArray();
        return true;
    });
    if (ok)
        archiveSource(directory, source, digest);
}

bool writeRecord(const QString &directory, const QString &name, const QString &legacy,
                 const QJsonObject &value, qint64 maxBytes)
{
    if (QJsonDocument(value).toJson(QJsonDocument::Compact).size() > maxBytes
        || (value.contains("schema") && value.value("schema").toDouble(-1) != 1))
        return false;
    JsonRead result;
    return recordTransaction(directory, name, legacy, maxBytes, &result, &value);
}

JsonRead readBookState(const Paths &paths, const QString &identity, const QString &legacy)
{
    auto result = readRecord(paths.directory, "book:" + identity,
                             legacy.isEmpty() ? paths.bookState(identity) : legacy);
    if (result.status == ReadStatus::Ok && result.object.value("book").toString() != identity)
        return { {}, ReadStatus::Invalid };
    return result;
}

void trimBookState(QJsonObject &checkpoint)
{
    const auto fits = [&checkpoint] {
        return QJsonDocument(checkpoint).toJson(QJsonDocument::Compact).size() <= maxJsonBytes;
    };
    // Stop at the first fit. Each check encodes the entire checkpoint.
    if (checkpoint.contains("main_text_hints")) {
        if (fits())
            return;
        checkpoint.remove("main_text_hints");
    }
    if (checkpoint.contains("whole_body_font")) {
        if (fits())
            return;
        checkpoint.remove("whole_body_font");
    }
    // The page estimate is optional and can be rebuilt. Its read spine items
    // go first, then the whole record.
    if (checkpoint.contains("page_estimate")) {
        if (fits())
            return;
        auto estimate = checkpoint.value("page_estimate").toObject();
        estimate.remove("read");
        checkpoint["page_estimate"] = estimate;
        if (fits())
            return;
        checkpoint.remove("page_estimate");
    }
    // Image views are optional. Trim their oldest entries rather than letting
    // them prevent a reading-position checkpoint from fitting its record limit.
    auto views = checkpoint.value("image_views").toArray();
    while (!views.isEmpty() && !fits()) {
        views.removeAt(0);
        if (views.isEmpty())
            checkpoint.remove("image_views");
        else
            checkpoint["image_views"] = views;
    }
}

namespace {
JsonRead readOrCopyBookState(const Paths &paths, const QString &identity,
                             const QByteArray &fingerprint, QByteArray key)
{
    auto stored = readBookState(paths, identity);
    // Other identities belong to an account and do not change with the file.
    if (stored.status != ReadStatus::Missing || !identity.startsWith("file://")
        || fingerprint.isEmpty())
        return stored;
    const bool ok = storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        // The reading history knows which copy was read last. Without it, take
        // the record that was added last.
        if (!query.prepare(
                    "SELECT CAST(payload AS BLOB) FROM book_state WHERE format=1 "
                    "AND identity LIKE 'file://%' AND instr(payload,CAST(? AS TEXT))>0 "
                    "ORDER BY (SELECT MAX(observed) FROM reading_sessions WHERE "
                    "reading_sessions.identity=book_state.identity AND book=CAST(? AS TEXT)) "
                    "DESC,rowid DESC"))
            return false;
        // A verified document alias points to the original history key.
        // Look that key up once, using the same index and recency rules.
        for (;;) {
            query.bindValue(0, key);
            query.bindValue(1, BookmarkStore::bookKey(identity, key).toUtf8());
            if (!query.exec())
                return false;
            QByteArray alias;
            while (query.next()) {
                const auto parsed = parseJsonObject(query.value(0).toByteArray());
                auto moved = parsed.object;
                if (parsed.status != ReadStatus::Ok || moved.value("schema").toDouble(-1) != 1)
                    continue;
                const auto hash = moved.value("fingerprint").toString().toLatin1();
                if (hash != key) {
                    if (key != fingerprint || hash.size() != 64
                        || moved.value("document_fingerprint").toString().toLatin1() != key)
                        continue;
                    // Content-key profiles are already ordered by their reading history.
                    // Only basename-key profiles need the second lookup.
                    if (!moved.value("uses_document_key").toBool()) {
                        if (alias.isEmpty())
                            alias = hash;
                        continue;
                    }
                }
                query.finish();
                if (key != fingerprint)
                    moved["document_fingerprint"] = QString::fromLatin1(fingerprint);
                moved["book"] = identity;
                trimBookState(moved);
                return recordTransaction(paths.directory, "book:" + identity, {}, maxJsonBytes,
                                         &stored, &moved, &db);
            }
            if (query.lastError().isValid() || alias.isEmpty())
                return !query.lastError().isValid();
            query.finish();
            key = alias;
        }
    });
    if (!ok)
        return { {}, ReadStatus::DatabaseError };
    return stored;
}
} // namespace

JsonRead readOpeningBookState(const Paths &paths, const QString &identity,
                              const QByteArray &fingerprint)
{
    return readOrCopyBookState(paths, identity, fingerprint, fingerprint);
}

JsonRead recoverDocumentState(const Paths &paths, const QString &identity,
                              const QByteArray &fingerprint, JsonRead stored,
                              const QStringList &extensions,
                              const std::function<QByteArray(const QString &)> &legacyDigest,
                              bool literalPaths)
{
    if (!identity.startsWith("file://") || fingerprint.isEmpty())
        return stored;
    // Nickel ContentIDs keep literal #, ? and percent sequences.
    const auto localPath = [literalPaths](const QString &id) {
        return literalPaths ? id.mid(7) : QUrl(id).toLocalFile();
    };
    const auto name = QFileInfo(localPath(identity)).fileName();
    if (stored.status == ReadStatus::Ok) {
        const auto old = stored.object.value("fingerprint").toString().toLatin1();
        if (!old.isEmpty() && old != fingerprint && !stored.object.contains("document_fingerprint")
            && legacyDigest(name) == old)
            stored.object["document_fingerprint"] = QString::fromLatin1(fingerprint);
        return stored;
    }
    if (stored.status != ReadStatus::Missing)
        return stored;

    // Before the first open after an upgrade we only know the old name.
    // Check recent sessions and newly saved books (even with history off).
    // Both lists use an index. Never reread a book for each missing file.
    QVector<QPair<QString, QByteArray>> candidates;
    const bool ok = profileTransaction(paths.directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        query.setForwardOnly(true);
        if (!query.exec(
                    "SELECT CAST(identity AS BLOB),CAST(payload AS BLOB),1 AS priority,started AS recent FROM "
                    "(SELECT identity,started FROM reading_sessions ORDER BY started DESC LIMIT 8) "
                    "JOIN book_state USING(identity) WHERE format=1 UNION ALL "
                    "SELECT CAST(identity AS BLOB),CAST(payload AS BLOB),0,recent FROM "
                    "(SELECT identity,payload,format,rowid AS recent FROM book_state ORDER BY rowid DESC LIMIT 8) "
                    "WHERE format=1 ORDER BY priority DESC,recent DESC"))
            return false;
        while (query.next()) {
            const auto id = QString::fromUtf8(query.value(0).toByteArray());
            if (!id.startsWith("file://"))
                continue;
            const auto path = localPath(id);
            const auto suffix = path.endsWith(".fb2.zip", Qt::CaseInsensitive)
                    ? QString("fb2.zip")
                    : QFileInfo(path).suffix();
            if (!extensions.contains(suffix, Qt::CaseInsensitive))
                continue;
            const auto record = parseJsonObject(query.value(1).toByteArray()).object;
            const auto hash = record.value("fingerprint").toString().toLatin1();
            if (record.value("schema") == 1 && record.value("book") == id && hash.size() == 64
                && !record.contains("document_fingerprint"))
                candidates.append(qMakePair(path, hash));
        }
        return !query.lastError().isValid();
    });
    if (!ok)
        return { {}, ReadStatus::DatabaseError };
    for (const auto &candidate : candidates) {
        const QFileInfo original(candidate.first);
        // The original can still be present for a same-name copy.
        if (original.fileName() != name && original.exists())
            continue;
        const auto verified = legacyDigest(original.fileName());
        if (verified.isEmpty() || (original.fileName() != name && verified != candidate.second))
            break;
        // Save the verified alias with the copy. Opening can stop before the first checkpoint.
        stored = readOrCopyBookState(paths, identity, fingerprint, verified);
        break;
    }
    return stored;
}

bool writeBookState(const Paths &paths, const QString &identity, const QJsonObject &value,
                    const QString &legacy)
{
    return value.value("book").toString() == identity
            && writeRecord(paths.directory, "book:" + identity,
                           legacy.isEmpty() ? paths.bookState(identity) : legacy, value);
}

namespace {
bool writeBookEdit(const Paths &paths, const QString &identity, QJsonObject book,
                   const QString &legacy, BookStateEdit edit)
{
    // The reader adds its dictionary choice after preparing the checkpoint.
    if (edit == BookStateEdit::DictionaryChoice)
        trimBookState(book);
    if (book.value("book").toString() != identity
        || (book.contains("schema") && book.value("schema").toDouble(-1) != 1)
        || QJsonDocument(book).toJson(QJsonDocument::Compact).size() > maxJsonBytes)
        return false;
    JsonRead result;
    return recordTransaction(paths.directory, "book:" + identity,
                             legacy.isEmpty() ? paths.bookState(identity) : legacy, maxJsonBytes,
                             &result, &book, nullptr, edit);
}
} // namespace

bool writeBookCheckpoint(const Paths &paths, const QString &identity, const QJsonObject &book,
                         const QString &legacy)
{
    return writeBookEdit(paths, identity, book, legacy, BookStateEdit::KeepDictionary);
}

bool writeBookDictionaryChoice(const Paths &paths, const QString &identity, const QJsonObject &book,
                               const QString &legacy)
{
    return writeBookEdit(paths, identity, book, legacy, BookStateEdit::DictionaryChoice);
}

bool writeReadingActivity(const Paths &paths, const QString &identity, const QJsonObject &book,
                          const QJsonObject &speed,
                          const std::function<bool(QSqlDatabase &)> &history, const QString &legacy)
{
    if ((book.contains("schema") && book.value("schema").toDouble(-1) != 1)
        || (speed.contains("schema") && speed.value("schema").toDouble(-1) != 1)
        || book.value("book").toString() != identity
        || QJsonDocument(book).toJson(QJsonDocument::Compact).size() > maxJsonBytes
        || QJsonDocument(speed).toJson(QJsonDocument::Compact).size() > maxJsonBytes)
        return false;
    return storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
        JsonRead result;
        if (!recordTransaction(paths.directory, "book:" + identity,
                               legacy.isEmpty() ? paths.bookState(identity) : legacy, maxJsonBytes,
                               &result, &book, &db, BookStateEdit::KeepDictionary))
            return false;
        if (!speed.isEmpty()
            && !recordTransaction(paths.directory, "reading-speed", paths.readingSpeed(),
                                  maxJsonBytes, &result, &speed, &db))
            return false;
        return !history || history(db);
    });
}

namespace {
constexpr auto sleepDefaultsMigrated = "sleep_defaults_migrated";

JsonRead normalizePreferences(const JsonRead &read)
{
    if (read.status != ReadStatus::Ok)
        return read;
    if (read.object.contains("schema") && read.object.value("schema").toDouble(-1) != 1)
        return { {}, ReadStatus::Unsupported };
    auto clean = appearance::cleanPreferences(read.object);
    if (!clean.value(sleepDefaultsMigrated).toBool()) {
        if (sleep::mode(clean) == sleep::Mode::Stock)
            clean[sleep::preferenceKey] = sleep::value(sleep::Mode::Cover);
        clean[sleepDefaultsMigrated] = true;
    }
    clean["schema"] = 1;
    return { clean, ReadStatus::Ok };
}

bool writeSettingsFile(const QString &path, const QJsonObject &object)
{
    const QJsonDocument document(object);
    auto bytes = document.toJson();
    // Older builds refuse settings over maxJsonBytes. The compact form keeps
    // the file readable for them as long as possible.
    if (bytes.size() > maxJsonBytes)
        bytes = document.toJson(QJsonDocument::Compact);
    return bytes.size() <= maxSettingsBytes && writeFileAtomically(path, bytes, "json-write");
}

bool savePreferences(const QString &path, const QJsonObject &object)
{
    if (object.contains("schema") && object.value("schema").toDouble(-1) != 1)
        return false;
    auto clean = appearance::cleanPreferences(object);
    clean[sleepDefaultsMigrated] = true;
    clean["schema"] = 1;
    return writeSettingsFile(path, clean);
}
} // namespace

JsonRead readPreferencesOnly(const QString &path)
{
    return normalizePreferences(readJsonFile(path, maxSettingsBytes));
}

JsonRead readPreferences(const QString &path)
{
    const auto raw = readJsonFile(path, maxSettingsBytes);
    auto clean = normalizePreferences(raw);
    if (clean.status == ReadStatus::Ok && clean.object != raw.object) {
        // A different preference may have changed since this thread read the
        // old format. Migrate the file the profile worker actually finds.
        if (!onWriterThread()) {
            if (!tryRunOnWriterThread([&] { clean = readPreferences(path); }))
                diagnostic("settings-cleanup-unsaved", {}, DiagnosticSeverity::Error);
            return clean;
        }
        if (!writeSettingsFile(path, clean.object))
            diagnostic("settings-cleanup-unsaved", {}, DiagnosticSeverity::Error);
    }
    return clean;
}

bool writePreferences(const QString &path, const QJsonObject &object)
{
    bool saved = false;
    runOnWriterThread([&] {
        const auto old = normalizePreferences(readJsonFile(path, maxSettingsBytes));
        if (old.status == ReadStatus::Ok || old.status == ReadStatus::Missing)
            saved = savePreferences(path, object);
    });
    return saved;
}

namespace {
void applyChanges(QJsonObject &current, const QJsonObject &before, const QJsonObject &after)
{
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key()))
            current.remove(it.key());
    for (auto it = after.begin(); it != after.end(); ++it) {
        const auto old = before.value(it.key());
        if (old == it.value())
            continue;
        if (it.value().isObject() && (old.isUndefined() || old.isObject())) {
            auto nested = current.value(it.key()).toObject();
            applyChanges(nested, old.toObject(), it.value().toObject());
            current[it.key()] = nested;
        } else {
            current[it.key()] = it.value();
        }
    }
}
} // namespace

bool updatePreferences(const QString &path, const QJsonObject &before, const QJsonObject &after)
{
    bool saved = false;
    runOnWriterThread([&] {
        const auto raw = readJsonFile(path, maxSettingsBytes);
        const auto read = normalizePreferences(raw);
        if (read.status != ReadStatus::Ok && read.status != ReadStatus::Missing)
            return;
        auto next = read.object;
        applyChanges(next, before, after);
        saved = (read.status == ReadStatus::Ok && next == raw.object)
                || savePreferences(path, next);
    });
    return saved;
}

namespace {
enum class Damage { None, Corrupt, Incompatible, Unreadable };

// Settings without a schema are older settings that reading upgrades. Other
// versioned files need their schema.
Damage jsonDamage(const QString &path, qint64 maxBytes, bool schemaRequired, int newestSchema = 1)
{
    const auto read = readJsonFile(path, maxBytes);
    switch (read.status) {
    case ReadStatus::Ok:
        break;
    case ReadStatus::Missing:
        return Damage::None;
    case ReadStatus::Unreadable:
        return Damage::Unreadable;
    default:
        return Damage::Corrupt;
    }
    const auto schema = read.object.value("schema");
    if (schema.isUndefined() && !schemaRequired)
        return Damage::None;
    if (!schema.isDouble())
        return Damage::Corrupt;
    const double version = schema.toDouble();
    if (version == 1 || version == newestSchema)
        return Damage::None;
    return version > newestSchema && version == std::floor(version) ? Damage::Incompatible
                                                                    : Damage::Corrupt;
}

std::mutex disabledLock;
QSet<QString> disabledProfiles;

bool syncDirectory(const QString &path)
{
    const int descriptor = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
        return false;
    const bool synced = ::fsync(descriptor) == 0;
    ::close(descriptor);
    return synced;
}

bool present(const QString &path)
{
    const QFileInfo file(path);
    return file.exists() || file.isSymLink();
}

// Moves `name` and any of its companion files, such as SQLite's log, into
// backups/ under one new name, so the set stays together. A backup never
// replaces an earlier one. A failed move puts back what it moved. Returns the
// backup's path relative to `directory`, or an empty string.
QString moveToBackups(const QString &directory, const QString &name, bool corrupt,
                      const QStringList &companions)
{
    const QDir profile(directory);
    const auto backups = profile.filePath("backups");
    const bool database = !companions.isEmpty();
    if (!profile.mkpath("backups") || QFileInfo(backups).isSymLink()
        || (database && !syncDirectory(backups)))
        return {};
    const QString kind = corrupt ? QStringLiteral(".corrupted") : QString();
    QString backup;
    for (int copy = 1; backup.isEmpty(); ++copy) {
        const auto candidate = "backups/" + name + kind
                + (copy > 1 ? '.' + QString::number(copy) : QString()) + ".bak";
        bool taken = present(profile.filePath(candidate));
        for (const auto &suffix : companions)
            taken = taken || present(profile.filePath(candidate + suffix));
        if (!taken)
            backup = candidate;
    }
    QStringList moved;
    const auto move = [&](const QString &from, const QString &to) {
        return ::rename(QFile::encodeName(profile.filePath(from)).constData(),
                        QFile::encodeName(profile.filePath(to)).constData())
                == 0;
    };
    QStringList sources;
    for (const auto &suffix : QStringList{ QString() } + companions) {
        struct stat info{};
        if (::lstat(QFile::encodeName(profile.filePath(name + suffix)).constData(), &info) != 0) {
            if (errno == ENOENT)
                continue;
            return {};
        }
        if (!S_ISREG(info.st_mode))
            return {};
        sources.append(suffix);
    }
    if (sources.isEmpty())
        return {};
    const auto marker = storage::profile::backupMarker(directory);
    if (database
        && (!writeJson(marker, qt::object({ { "file", name }, { "backup", backup } }))
            || !syncDirectory(directory)))
        return {};
    const auto rollback = [&] {
        bool restored = true;
        for (const auto &done : moved)
            if (!move(backup + done, name + done))
                restored = false;
        if (database && restored && syncDirectory(backups) && syncDirectory(directory))
            QFile::remove(marker);
        return QString();
    };
    for (const auto &suffix : sources) {
        if (!move(name + suffix, backup + suffix))
            return rollback();
        moved.append(suffix);
    }
    if (!syncDirectory(backups) || !syncDirectory(directory)) {
        diagnostic("profile-backup-sync-failed", { { "backup", backup } },
                   DiagnosticSeverity::Warning);
        if (database)
            return rollback();
    }
    if (database && (!QFile::remove(marker) || !syncDirectory(directory)))
        return {};
    return backup;
}

// Whether the marker of an interrupted backup can go, because every file is
// still in its place. A set that moved in part keeps its marker.
bool clearUnusedBackupMarker(const QString &directory, const QStringList &companions)
{
    const QDir profile(directory);
    const auto marker = profile::backupMarker(directory);
    struct stat info{};
    const auto markerPath = QFile::encodeName(marker);
    if (::lstat(markerPath.constData(), &info) != 0)
        return errno == ENOENT;
    if (!S_ISREG(info.st_mode))
        return false;
    const auto record = readJson(marker);
    const auto file = record.value("file").toString();
    const auto backup = record.value("backup").toString();
    if (file.isEmpty() || backup.isEmpty()
        || ::lstat(QFile::encodeName(profile.filePath(file)).constData(), &info) != 0
        || !S_ISREG(info.st_mode))
        return false;
    // A failed lookup can hide a companion left behind by a partial rollback.
    for (const auto &suffix : QStringList{ QString() } + companions) {
        const auto destination = QFile::encodeName(profile.filePath(backup + suffix));
        if (::lstat(destination.constData(), &info) == 0 || errno != ENOENT)
            return false;
    }
    return QFile::remove(marker) && syncDirectory(directory);
}

// Only a foreground opening or the Library prepares saved data.
bool recoverSavedData(const Paths &paths, ProfileRecovery *recovery)
{
    using Problem = ProfileRecovery::Problem;
    const auto failed = [&](const QString &file, Problem problem = Problem::Storage) {
        recovery->problem = problem;
        diagnostic("profile-recovery-failed",
                   { { "file", file }, { "problem", int(recovery->problem) } },
                   DiagnosticSeverity::Error);
        return false;
    };
    const auto moveAside = [&](const QString &file, Damage damage,
                               const QStringList &companions = {}) {
        const auto backup =
                moveToBackups(paths.directory, file, damage == Damage::Corrupt, companions);
        if (backup.isEmpty())
            return false;
        recovery->backups.append(backup);
        diagnostic("profile-recovered", { { "file", file }, { "backup", backup } },
                   DiagnosticSeverity::Warning);
        return true;
    };
    const auto database = QFileInfo(paths.database()).fileName();
    const auto disable = [&] {
        {
            std::lock_guard<std::mutex> lock(disabledLock);
            disabledProfiles.insert(paths.directory);
        }
        return failed(database, Problem::Backup);
    };
    const QStringList logs{ "-wal", "-journal", "-shm" };
    if (profileDisabled(paths.directory) || !clearUnusedBackupMarker(paths.directory, logs))
        return disable();
    const auto settings = QFileInfo(paths.preferences()).fileName();
    switch (const auto damage = jsonDamage(paths.preferences(), maxSettingsBytes, false)) {
    case Damage::None:
        break;
    case Damage::Unreadable:
        return failed(settings);
    default:
        if (!tryStartWriterThread() || !moveAside(settings, damage)
            || !writePreferences(paths.preferences(), {}))
            return failed(settings);
        recovery->settings = true;
    }
    const auto account = QFileInfo(paths.syncAccount()).fileName();
    switch (const auto damage =
                    jsonDamage(paths.syncAccount(), maxJsonBytes, true, basicSyncAccountSchema)) {
    case Damage::None:
        break;
    case Damage::Unreadable:
        return failed(account);
    default:
        if (!moveAside(account, damage))
            return failed(account);
        recovery->syncAccount = true;
    }
    if (!annotationDatabaseEnabled())
        return true;
    QString error;
    auto state = inspectProfileDatabase(paths.directory, &error);
    const auto readFailed = [&] {
        return state == ProfileDatabaseState::Corrupt
                || (state == ProfileDatabaseState::Unavailable
                    && error == QLatin1String("database-io"));
    };
    // A single failed read is not damage yet. No book is open here.
    for (int attempt = 0; attempt < 2 && readFailed(); ++attempt) {
        QThread::msleep(200);
        state = inspectProfileDatabase(paths.directory, &error);
    }
    // A lock or a full disk can prevent a migration from writing or committing
    // even when the old profile is intact. Leave it in place for the next open.
    if (state == ProfileDatabaseState::InUse
        || (state == ProfileDatabaseState::Unavailable && !readFailed())) {
        const bool writeFailed = error == QLatin1String("database-read-only")
                || error == QLatin1String("database-write")
                || error == QLatin1String("database-commit")
                || error == QLatin1String("database-journal");
        return failed(database, writeFailed ? Problem::Write : Problem::Storage);
    }

    const auto hasFiles = [&](const QString &file) {
        for (const auto &suffix : QStringList{ QString() } + logs)
            if (present(file + suffix))
                return true;
        return false;
    };
    const bool pending = hasFiles(paths.database() + ".repaired");
    const bool missing = state == ProfileDatabaseState::Missing;
    const bool replace = readFailed() || state == ProfileDatabaseState::Incompatible
            || (missing && hasFiles(paths.database()));
    if (!pending && !replace)
        return true;

    // Keep an older build's unfinished repair as evidence. Never install it
    // over a current database, even if the copy looks complete.
    bool backedUp = false;
    if (!tryRunOnWriterThread([&] {
            closeProfile();
            if (pending && !moveAside(database + ".repaired", Damage::Incompatible, logs))
                return;
            if (replace) {
                diagnostic("profile-database-rejected", { { "error_code", error } },
                           DiagnosticSeverity::Warning);
                if (!moveAside(database,
                               state == ProfileDatabaseState::Incompatible ? Damage::Incompatible
                                                                           : Damage::Corrupt,
                               logs))
                    return;
            }
            backedUp = true;
        })
        || !backedUp)
        return disable();
    if (replace || missing) {
        if (!profileTransaction(paths.directory, [](QSqlDatabase &) { return true; })
            || inspectProfileDatabase(paths.directory) != ProfileDatabaseState::Ready)
            return failed(database, Problem::FreshDatabase);
        recovery->database = true;
    }
    return true;
}
} // namespace

bool profileDisabled(const QString &directory)
{
    std::lock_guard<std::mutex> lock(disabledLock);
    return disabledProfiles.contains(directory);
}

bool prepareProfile(const Paths &paths, ProfileRecovery *recovery)
{
    if (paths.directory.isEmpty())
        return false;
    ProfileRecovery recovered;
    const bool usable = recoverSavedData(paths, &recovered);
    if (!usable) {
        if (recovery)
            *recovery = std::move(recovered);
        return false;
    }
    migratePreviews(paths.previews());
    const QDir directory(paths.directory);
    // One damaged old file must not keep the other books closed.
    bool readingDataSkipped = false;
    const auto skip = [&](const QString &path, bool readingData = true) {
        readingDataSkipped |= readingData;
        const auto file = directory.relativeFilePath(path);
        recovered.skipped.append(file);
        diagnostic("profile-import-skipped", { { "file", file } }, DiagnosticSeverity::Warning);
    };
    // Beta 3 and earlier stored reading positions and bookmarks as JSON.
    // Beta 4 switched to SQLite. Keep this import for profiles that skipped that upgrade.
    const QRegularExpression bookName("^" + QRegularExpression::escape(paths.bookPrefix)
                                      + "[0-9a-f]{64}\\.json$");
    for (const auto &file : directory.entryInfoList({ "*.json" }, QDir::Files | QDir::NoSymLinks)) {
        if (!bookName.match(file.fileName()).hasMatch())
            continue;
        const auto read = readJsonFile(file.absoluteFilePath());
        const auto identity = read.object.value("book").toString();
        if (read.status != ReadStatus::Ok || identity.isEmpty()
            || QFileInfo(paths.bookState(identity)).fileName() != file.fileName()
            || readBookState(paths, identity).status != ReadStatus::Ok)
            skip(file.absoluteFilePath());
    }
    for (const auto *name : { "reading-speed", "last-book" }) {
        const auto source = directory.filePath(QString::fromLatin1(name) + ".json");
        if (QFileInfo::exists(source)
            && readRecord(paths.directory, QString::fromLatin1(name), source,
                          qstrcmp(name, "last-book") == 0 ? 256 * 1024 : maxJsonBytes)
                            .status
                    != ReadStatus::Ok)
            skip(source);
    }
    if (annotationDatabaseEnabled() && QFileInfo(paths.annotations()).isSymLink()) {
        skip(paths.annotations());
    } else if (annotationDatabaseEnabled()) {
        const QDir annotations(paths.annotations());
        const auto folders =
                annotations.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const auto &folder : folders) {
            if (folder.fileName() == ".index")
                continue;
            const auto bookFile = folder.filePath() + "/book.json";
            if (QFileInfo(bookFile).isSymLink()) {
                skip(folder.filePath());
                continue;
            }
            const auto metadata = readJsonFile(bookFile, BookmarkStore::maxFileBytes);
            const auto identity = metadata.object.value("identity").toString();
            const auto fingerprint = metadata.object.value("fingerprint").toString().toLatin1();
            if (metadata.status != ReadStatus::Ok
                || metadata.object.value("version") != QJsonValue(1) || identity.isEmpty()
                || BookmarkStore::bookKey(identity, fingerprint) != folder.fileName()) {
                skip(folder.filePath());
                continue;
            }
            bool recognized = true;
            for (const auto &entry :
                 QDir(folder.filePath()).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot)) {
                if (!entry.isFile() || entry.isSymLink()
                    || (entry.fileName() != "book.json" && entry.fileName() != "bookmarks.json"
                        && entry.fileName() != "highlights.json")) {
                    recognized = false;
                    break;
                }
                const auto source = readJsonFile(entry.filePath(), 8 * 1024 * 1024);
                if (source.status != ReadStatus::Ok
                    || source.object.value("version") != QJsonValue(1))
                    recognized = false;
            }
            if (!recognized) {
                skip(folder.filePath());
                continue;
            }
            QVector<Bookmark> bookmarks;
            AnnotationDatabaseState state;
            QString error;
            if (!AnnotationDatabase::load({ paths.annotations(), identity,
                                            metadata.object.value("title").toString(),
                                            folder.fileName(), fingerprint, paths.database() },
                                          &bookmarks, &state, &error)) {
                skip(folder.filePath());
                continue;
            }
            const auto backup = paths.directory + "/migration-backup/annotations";
            if (!QDir().mkpath(backup)
                || !QDir().rename(folder.filePath(), backup + '/' + folder.fileName()))
                skip(folder.filePath());
        }
        // The path lookup index is derived from the old annotation folders.
        // Keep it with the import snapshots rather than mixing it into caches.
        const auto index = annotations.filePath(".index");
        if (QFileInfo::exists(index) && !QFileInfo(index).isSymLink()) {
            const auto backup = paths.directory + "/migration-backup/annotations";
            if (!QDir().mkpath(backup) || !QDir().rename(index, backup + "/.index"))
                skip(index, false);
        }
        QDir().rmdir(paths.annotations());
    }
    if (QFileInfo::exists(paths.preferences())) {
        const auto settings = readPreferences(paths.preferences());
        if (settings.status != ReadStatus::Ok)
            skip(paths.preferences());
    }
    // Startup can already have created the new diagnostic log. Keep the old
    // reports with the import snapshots so neither copy replaces the other.
    const auto diagnostics = directory.filePath("migration-backup/diagnostics");
    for (const auto *name :
         { "state.json", "session.json", "events.jsonl", "events.jsonl.previous" }) {
        const auto source = directory.filePath(QString::fromLatin1(name));
        if (QFileInfo::exists(source) && !QFileInfo(source).isSymLink()) {
            if (!QDir().mkpath(diagnostics)
                || !QFile::rename(source, diagnostics + '/' + QString::fromLatin1(name)))
                skip(source, false);
        }
    }
    // Skipped files stay in place, so later openings skip them again.
    const auto told = QStringLiteral("import-notice");
    recovered.importFailed = readingDataSkipped
            && readRecord(paths.directory, told, {}).status == ReadStatus::Missing
            && writeRecord(paths.directory, told, {}, qt::object({ { "shown", true } }));
    if (recovery)
        *recovery = std::move(recovered);
    return true;
}
} // namespace kobalt::storage
