#include "annotation_database.h"
#include "bookmark_store.h"
#include "highlight_store.h"
#include "profile_connection.h"
#include "profile_database.h"
#include "reader_storage.h"
#include "support/qt_compat.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <functional>
#include <algorithm>
#include <limits>
#include <utility>

namespace kobalt {
namespace {
using storage::profileBytes;
using storage::profile::check;
using storage::profile::Connection;
using storage::profile::Failure;
using storage::profile::guarded;
constexpr int bookmarkKind = 0, highlightKind = 1;

void execute(QSqlQuery &q)
{
    check(q.exec(), "database-write");
}

QString sqlString(const QString &text)
{
    return text.isNull() ? QStringLiteral("") : text;
}

QString listName(int kind)
{
    return kind == highlightKind ? "highlights" : "bookmarks";
}

qint64 limit(int kind)
{
    return kind == highlightKind ? HighlightStore::maxFileBytes : BookmarkStore::maxFileBytes;
}

QByteArray document(int kind, const QJsonArray &rows)
{
    return QJsonDocument(qt::object({ { "version", 1 }, { listName(kind), rows } })).toJson();
}

int documentBase(int kind)
{
    static const auto base = [](int k) {
        const QJsonObject empty;
        return 2 * document(k, qt::array({ empty })).size()
                - document(k, qt::array({ empty, empty })).size();
    };
    static const int bookmarks = base(bookmarkKind), highlights = base(highlightKind);
    return kind == highlightKind ? highlights : bookmarks;
}

QJsonObject object(const Highlight &h, int kind)
{
    if (kind == highlightKind)
        return highlightJson(h);
    return bookmarkJson({ h.start, h.chapter, h.text, h.created });
}

int rowBytes(const Highlight &h, int kind)
{
    return document(kind, qt::array({ object(h, kind) })).size() - documentBase(kind);
}

qint64 totalBytes(const QHash<QString, int> &sizes, int kind)
{
    if (sizes.isEmpty())
        return document(kind, {}).size();
    qint64 result = documentBase(kind);
    for (auto it = sizes.begin(); it != sizes.end(); ++it)
        result += it.value();
    return result;
}

bool same(const Highlight &a, const Highlight &b)
{
    return a.id == b.id && a.start == b.start && a.end == b.end && a.text == b.text
            && a.chapter == b.chapter && a.detailsLoaded == b.detailsLoaded
            && a.bookmarkNoteReference == b.bookmarkNoteReference
            && a.bookmarkName == b.bookmarkName && a.bookmarkIcon == b.bookmarkIcon
            && a.created == b.created && a.color == b.color && a.style == b.style
            && a.note == b.note && a.chosenStart == b.chosenStart && a.chosenEnd == b.chosenEnd
            && a.sentenceStartPolicy == b.sentenceStartPolicy
            && a.sentenceEndPolicy == b.sentenceEndPolicy;
}

void validate(const QVector<Highlight> &rows, int kind, bool allowCompact = false)
{
    check(rows.size() <= 2000, "storage-limit");
    QSet<QString> ids;
    for (const auto &h : rows) {
        check(!ids.contains(h.id), "invalid-annotation");
        ids.insert(h.id);
        if (kind == highlightKind) {
            if (allowCompact && !h.detailsLoaded)
                check(validHighlightMetadata(h) && h.text.isEmpty() && h.chapter.isEmpty()
                              && h.note.isEmpty(),
                      "invalid-highlight");
            else
                check(validHighlight(h), "invalid-highlight");
        } else
            check(!h.start.isEmpty() && h.start.size() <= 4096 && h.chapter.size() <= 512
                          && h.text.size() <= 512 && h.bookmarkName.size() <= 128
                          && h.bookmarkIcon.size() <= 64 && h.bookmarkNoteReference.size() <= 4096,
                  "invalid-bookmark");
    }
}

QVector<Highlight> normalized(const QVector<Bookmark> &marks)
{
    QVector<Highlight> rows;
    QSet<QString> assigned;
    for (const auto &b : marks)
        if (!b.localId.isEmpty())
            assigned.insert(b.localId);
    QHash<QString, int> occurrences;
    for (const auto &b : marks) {
        Highlight h;
        h.id = b.localId;
        if (h.id.isEmpty()) {
            // New and legacy JSON bookmarks have no row ID. Keep the existing
            // derivation, skipping IDs already held by a surviving duplicate.
            const auto key = QString::fromLatin1(
                    QCryptographicHash::hash(
                            b.position.toUtf8() + QByteArray(1, '\0')
                                    + b.created.toUTC().toString(Qt::ISODate).toUtf8(),
                            QCryptographicHash::Sha256)
                            .toHex());
            do {
                h.id = key + '-' + QString::number(occurrences[key]++);
            } while (assigned.contains(h.id));
        }
        h.start = b.position;
        h.chapter = b.chapter;
        h.text = b.excerpt;
        h.created = b.created;
        h.bookmarkName = b.name;
        h.bookmarkIcon = b.icon;
        h.bookmarkNoteReference = b.noteReference;
        rows.append(h);
    }
    return rows;
}

// Optional profile record, updated in the same transaction and revision as
// its bookmark list. Missing metadata means an ordinary bookmark.
QJsonObject readPins(Connection &c, const QString &key)
{
    QSqlQuery q(c.db);
    check(q.prepare(
                  "SELECT format,length(CAST(payload AS BLOB)),CAST(payload AS BLOB) FROM profile_state WHERE name=?"),
          "invalid-database");
    q.addBindValue("bookmark-pins:" + key);
    check(q.exec(), "invalid-database");
    if (!q.next()) {
        check(!q.lastError().isValid(), "invalid-database");
        return {};
    }
    check(q.value(0).toInt() == 1 && q.value(1).toInt() <= 262144, "invalid-bookmark-pins");
    const auto document = QJsonDocument::fromJson(q.value(2).toByteArray());
    check(document.isObject(), "invalid-bookmark-pins");
    const auto pins = document.object();
    check(pins.size() <= BookmarkStore::maxBookmarks, "invalid-bookmark-pins");
    int count = 0;
    for (auto it = pins.begin(); it != pins.end(); ++it) {
        const auto pin = it.value().toObject();
        const auto reference = pin.value("note_reference");
        check((reference.isUndefined()
               || (reference.isString() && reference.toString().size() <= 4096))
                      && it.value().isObject() && pin.value("name").isString()
                      && pin.value("icon").isString() && pin.value("name").toString().size() <= 128
                      && (pin.value("icon").toString().isEmpty()
                          || ++count <= BookmarkStore::maxPins)
                      && pin.value("icon").toString().size() <= 64,
              "invalid-bookmark-pins");
    }
    return pins;
}

void writePins(Connection &c, const QString &key, const QVector<Highlight> &rows)
{
    const auto old = readPins(c, key);
    QJsonObject pins;
    for (const auto &row : rows)
        if (!row.bookmarkIcon.isEmpty() || !row.bookmarkName.isEmpty()
            || !row.bookmarkNoteReference.isEmpty()) {
            auto pin = qt::object({ { "name", row.bookmarkName }, { "icon", row.bookmarkIcon } });
            if (!row.bookmarkNoteReference.isEmpty())
                pin["note_reference"] = row.bookmarkNoteReference;
            pins[row.id] = pin;
        }
    check(std::count_if(rows.cbegin(), rows.cend(),
                        [](const Highlight &row) { return !row.bookmarkIcon.isEmpty(); })
                  <= BookmarkStore::maxPins,
          "bookmark-pin-limit");
    if (pins == old)
        return;
    const auto payload = QJsonDocument(pins).toJson(QJsonDocument::Compact);
    check(payload.size() <= 262144, "storage-limit");
    QSqlQuery q(c.db);
    check(q.prepare(
                  "INSERT OR REPLACE INTO profile_state(name,format,revision,payload) VALUES(?,1,0,CAST(? AS TEXT))"),
          "database-write");
    q.addBindValue("bookmark-pins:" + key);
    q.addBindValue(payload);
    execute(q);
}

void putBook(Connection &c, const AnnotationBook &book)
{
    check(QJsonDocument(qt::object({ { "version", 1 },
                                     { "identity", book.identity },
                                     { "title", book.title },
                                     { "fingerprint", QString::fromLatin1(book.fingerprint) } }))
                          .toJson()
                          .size()
                  <= BookmarkStore::maxFileBytes,
          "storage-limit");
    QSqlQuery q(c.db);
    check(q.prepare(
                  "INSERT OR IGNORE INTO books VALUES(CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT))"),
          "database-write");
    q.addBindValue(profileBytes(book.key));
    q.addBindValue(profileBytes(book.identity));
    q.addBindValue(profileBytes(QString::fromLatin1(book.fingerprint)));
    q.addBindValue(profileBytes(book.title));
    execute(q);
    check(q.prepare(
                  "UPDATE books SET identity=CAST(? AS TEXT),fingerprint=CAST(? AS TEXT),title=CAST(? AS TEXT) WHERE book=?"),
          "database-write");
    q.addBindValue(profileBytes(book.identity));
    q.addBindValue(profileBytes(QString::fromLatin1(book.fingerprint)));
    q.addBindValue(profileBytes(book.title));
    q.addBindValue(book.key);
    execute(q);
}

Highlight readHighlight(const QSqlQuery &q, bool compact = false)
{
    Highlight h;
    h.id = storage::profileText(q.value(0));
    h.start = storage::profileText(q.value(1));
    h.end = storage::profileText(q.value(2));
    h.text = storage::profileText(q.value(3));
    h.chapter = storage::profileText(q.value(4));
    h.created = QDateTime::fromString(storage::profileText(q.value(5)), Qt::ISODate).toUTC();
    h.color = storage::profileText(q.value(6));
    h.style = storage::profileText(q.value(7));
    h.note = storage::profileText(q.value(8));
    h.chosenStart = storage::profileText(q.value(9));
    h.chosenEnd = storage::profileText(q.value(10));
    const int startPolicy = q.value(11).toInt(), endPolicy = q.value(12).toInt();
    check((startPolicy == 0 || startPolicy == 1) && (endPolicy == 0 || endPolicy == 1),
          "invalid-database");
    h.sentenceStartPolicy = startPolicy;
    h.sentenceEndPolicy = endPolicy;
    check((startPolicy || h.chosenStart.isEmpty()) && (endPolicy || h.chosenEnd.isEmpty()),
          "invalid-database");
    h.detailsLoaded = !compact;
    h.compactNote = compact && q.value(16).toInt() != 0;
    return h;
}

// The old writer counted a lone high surrogate as a six-byte JSON escape.
// UTF-8 conversion dropped or replaced it at the old truncation limit.
bool legacyBookmarkSize(const Highlight &h, int excess)
{
    const auto difference = [](const QString &field, int limit) {
        if (field.size() == limit - 1)
            return 6;
        if (field.size() != limit)
            return 0;
        if (field.endsWith(QLatin1Char('?')))
            return 6 - 1;
        if (field.endsWith(QChar::ReplacementCharacter))
            return 6 - 3;
        return 0;
    };
    const int excerpt = difference(h.text, 200) + difference(h.text, 256) + difference(h.text, 512);
    const int chapter = difference(h.chapter, 512);
    return excess > 0 && (excess == excerpt || excess == chapter || excess == excerpt + chapter);
}

QVector<Highlight> readRows(Connection &c, const QString &key, int kind,
                            AnnotationDatabaseState *state, bool compact = false,
                            QHash<QString, int> *corrected = nullptr)
{
    QSqlQuery list(c.db);
    list.setForwardOnly(true);
    check(list.prepare(
                  "SELECT revision,row_count,bytes,CAST(source_key AS BLOB) FROM lists WHERE book=? AND kind=?"),
          "invalid-database");
    list.addBindValue(key);
    list.addBindValue(kind);
    check(list.exec() && list.next(), "invalid-database");
    AnnotationDatabaseState loaded;
    loaded.revision = list.value(0).toLongLong();
    const int expected = list.value(1).toInt();
    const qint64 bytes = list.value(2).toLongLong();
    loaded.adoptedFrom = storage::profileText(list.value(3));
    check(loaded.revision >= 0 && expected >= 0 && expected <= 2000 && bytes >= 0
                  && bytes <= limit(kind),
          "invalid-database");
    list.finish();
    // Reject oversized fields inside SQLite before transferring their payloads
    // into QStrings. Actual UTF-16 and JSON byte limits are checked below.
    QSqlQuery bounds(c.db);
    bounds.setForwardOnly(true);
    QString status = QStringLiteral(
            "SELECT max(CASE WHEN "
            "length(CAST(id AS BLOB))>512 OR length(CAST(start AS BLOB))>16384 OR "
            "length(CAST(end AS BLOB))>16384 OR length(CAST(text AS BLOB))>? OR "
            "length(CAST(chapter AS BLOB))>2048 OR length(CAST(created AS BLOB))>128 OR "
            "length(CAST(color AS BLOB))>256 OR length(CAST(style AS BLOB))>256 OR "
            "length(CAST(note AS BLOB))>262144 OR length(CAST(chosen_start AS BLOB))>16384 OR "
            "length(CAST(chosen_end AS BLOB))>16384 THEN 2 "
            "WHEN (start_policy=0 AND chosen_start<>'') OR (end_policy=0 AND chosen_end<>'') ");
    if (compact)
        status += QStringLiteral(
                "OR typeof(text)<>'text' OR typeof(chapter)<>'text' OR typeof(note)<>'text' OR "
                "typeof(id)<>'text' OR typeof(start)<>'text' OR typeof(end)<>'text' OR "
                "typeof(created)<>'text' OR typeof(color)<>'text' OR typeof(style)<>'text' OR "
                "typeof(chosen_start)<>'text' OR typeof(chosen_end)<>'text' OR "
                "typeof(bytes)<>'integer' OR bytes<=0 OR bytes>8388608 OR "
                "typeof(ordinal)<>'integer' OR ordinal<0 OR "
                "typeof(start_policy)<>'integer' OR typeof(end_policy)<>'integer' OR "
                "length(CAST(text AS BLOB))=0 OR length(CAST(text AS BLOB))+"
                "length(CAST(chapter AS BLOB))+length(CAST(note AS BLOB))+length(CAST(id AS BLOB))+"
                "length(CAST(start AS BLOB))+length(CAST(end AS BLOB))+length(CAST(created AS BLOB))+"
                "length(CAST(color AS BLOB))+length(CAST(style AS BLOB))+length(CAST(chosen_start AS BLOB))+"
                "length(CAST(chosen_end AS BLOB))>bytes ");
    if (kind == bookmarkKind)
        status += QStringLiteral(
                "OR end<>'' OR note<>'' OR chosen_start<>'' OR chosen_end<>'' OR "
                "start_policy<>0 OR end_policy<>0 OR color<>'gray' OR style<>'shaded' ");
    status += QStringLiteral("THEN 1 ELSE 0 END) FROM entries WHERE book=? AND kind=?");
    check(bounds.prepare(status), "invalid-database");
    bounds.addBindValue(kind == highlightKind ? 4 * HighlightStore::maxTextUnits : 2048);
    bounds.addBindValue(key);
    bounds.addBindValue(kind);
    check(bounds.exec() && bounds.next(), "storage-limit");
    const int problem = bounds.value(0).toInt();
    check(problem != 2, "storage-limit");
    check(problem == 0, "invalid-database");
    bounds.finish();
    QSqlQuery q(c.db);
    q.setForwardOnly(true);
    const auto projection = compact
            ? QStringLiteral(
                      "CAST(id AS BLOB),CAST(start AS BLOB),CAST(end AS BLOB),X'',X'',CAST(created AS BLOB),"
                      "CAST(color AS BLOB),CAST(style AS BLOB),X'',CAST(chosen_start AS BLOB),CAST(chosen_end AS BLOB),"
                      "start_policy,end_policy,bytes,ordinal,typeof(ordinal),note<>''")
            : QStringLiteral(
                      "CAST(id AS BLOB),CAST(start AS BLOB),CAST(end AS BLOB),CAST(text AS BLOB),CAST(chapter AS BLOB),"
                      "CAST(created AS BLOB),CAST(color AS BLOB),CAST(style AS BLOB),CAST(note AS BLOB),"
                      "CAST(chosen_start AS BLOB),CAST(chosen_end AS BLOB),start_policy,end_policy,bytes,ordinal,typeof(ordinal),note<>''");
    check(q.prepare("SELECT " + projection
                    + " FROM entries WHERE book=? AND kind=? ORDER BY ordinal"),
          "invalid-database");
    q.addBindValue(key);
    q.addBindValue(kind);
    check(q.exec(), "invalid-database");
    QVector<Highlight> rows;
    qint64 lastOrdinal = -1;
    qint64 actualBytes = documentBase(kind);
    QHash<QString, int> storedSizes;
    while (q.next()) {
        check(rows.size() < 2000, "storage-limit");
        auto h = readHighlight(q, compact);
        int size = q.value(13).toInt();
        const qint64 ordinal = q.value(14).toLongLong();
        check(size > 0 && size <= limit(kind) && q.value(15).toString() == QStringLiteral("integer")
                      && ordinal >= 0 && ordinal > lastOrdinal,
              "invalid-database");
        lastOrdinal = ordinal;
        loaded.ordinals.append(ordinal);
        if (kind == highlightKind)
            check(compact ? validHighlightMetadata(h) : validHighlight(h), "invalid-highlight");
        else
            check(!h.start.isEmpty() && h.start.size() <= 4096 && h.chapter.size() <= 512
                          && h.text.size() <= 512,
                  "invalid-bookmark");
        check(!loaded.rowBytes.contains(h.id), "invalid-database");
        storedSizes.insert(h.id, size);
        if (const int actual = compact ? size : rowBytes(h, kind); actual != size) {
            check(kind == bookmarkKind && legacyBookmarkSize(h, size - actual), "invalid-database");
            size = actual;
            if (corrected)
                corrected->insert(h.id, size);
        }
        actualBytes += size;
        check(actualBytes <= limit(kind), "storage-limit");
        loaded.rowBytes.insert(h.id, size);
        rows.append(h);
    }
    check(!q.lastError().isValid(), "invalid-database");
    check(rows.size() == expected && loaded.rowBytes.size() == rows.size()
                  && totalBytes(storedSizes, kind) == bytes,
          "invalid-database");
    if (kind == bookmarkKind) {
        const auto pins = readPins(c, key);
        for (auto &row : rows) {
            const auto pin = pins.value(row.id).toObject();
            row.bookmarkName = pin.value("name").toString();
            row.bookmarkIcon = pin.value("icon").toString();
            row.bookmarkNoteReference = pin.value("note_reference").toString();
        }
    }
    *state = loaded;
    return rows;
}

void insertRow(QSqlQuery &q, const AnnotationBook &book, int kind, const Highlight &h,
               qint64 ordinal, int bytes)
{
    const QVariantList values{ profileBytes(book.key),
                               kind,
                               profileBytes(h.id),
                               ordinal,
                               profileBytes(h.start),
                               profileBytes(h.end),
                               profileBytes(h.text),
                               profileBytes(h.chapter),
                               profileBytes(h.created.toUTC().toString(Qt::ISODate)),
                               profileBytes(h.color),
                               profileBytes(h.style),
                               profileBytes(h.note),
                               profileBytes(h.sentenceStartPolicy ? h.chosenStart : QString()),
                               profileBytes(h.sentenceEndPolicy ? h.chosenEnd : QString()),
                               h.sentenceStartPolicy ? 1 : 0,
                               h.sentenceEndPolicy ? 1 : 0,
                               bytes };
    for (int i = 0; i < values.size(); ++i)
        q.bindValue(i, values[i]);
    execute(q);
}

void prepareInsert(QSqlQuery &q)
{
    // Bind UTF-8 bytes then cast to TEXT. QString binding uses SQLite's UTF-16
    // entry point, which consumes an initial FEFF as a byte-order marker.
    check(q.prepare(
                  "INSERT OR REPLACE INTO entries VALUES(CAST(? AS TEXT),?,CAST(? AS TEXT),?,"
                  "CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),"
                  "CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),?,?,?)"),
          "database-write");
}

void revision(Connection &c, const QString &key, int kind, qint64 expected)
{
    QSqlQuery q(c.db);
    check(q.prepare("SELECT revision FROM lists WHERE book=? AND kind=?"), "invalid-database");
    q.addBindValue(key);
    q.addBindValue(kind);
    check(q.exec() && q.next() && expected >= 0 && q.value(0).toLongLong() == expected,
          "stale-annotations");
}

void saveCorrectedSizes(Connection &c, const QString &key, const AnnotationDatabaseState &state,
                        const QHash<QString, int> &corrected)
{
    c.begin();
    revision(c, key, bookmarkKind, state.revision);
    QSqlQuery row(c.db);
    check(row.prepare("UPDATE entries SET bytes=? WHERE book=? AND kind=? AND id=CAST(? AS TEXT)"),
          "database-write");
    for (auto it = corrected.cbegin(); it != corrected.cend(); ++it) {
        const QVariantList values{ it.value(), key, bookmarkKind, profileBytes(it.key()) };
        for (int i = 0; i < values.size(); ++i)
            row.bindValue(i, values[i]);
        execute(row);
        check(row.numRowsAffected() == 1, "database-write");
    }
    QSqlQuery list(c.db);
    check(list.prepare("UPDATE lists SET bytes=? WHERE book=? AND kind=?"), "database-write");
    list.addBindValue(totalBytes(state.rowBytes, bookmarkKind));
    list.addBindValue(key);
    list.addBindValue(bookmarkKind);
    execute(list);
    c.commit();
    diagnostic("bookmark-sizes-repaired", { { "rows", int(corrected.size()) } },
               DiagnosticSeverity::Warning);
}

void prepareDetail(QSqlQuery &q)
{
    // Each execution reads one row. Skip Qt's result cache for every ID in an export.
    q.setForwardOnly(true);
    // Bounds stay inside SQL so malformed payloads cannot allocate unbounded
    // QStrings before full UTF-16 and canonical byte validation below.
    check(q.prepare(
                  "SELECT CAST(id AS BLOB),CAST(start AS BLOB),CAST(end AS BLOB),CAST(text AS BLOB),CAST(chapter AS BLOB),"
                  "CAST(created AS BLOB),CAST(color AS BLOB),CAST(style AS BLOB),CAST(note AS BLOB),"
                  "CAST(chosen_start AS BLOB),CAST(chosen_end AS BLOB),start_policy,end_policy,bytes "
                  "FROM entries WHERE book=? AND kind=1 AND id=CAST(? AS TEXT) AND "
                  "length(CAST(id AS BLOB))<=512 AND length(CAST(start AS BLOB))<=16384 AND "
                  "length(CAST(end AS BLOB))<=16384 AND length(CAST(text AS BLOB)) BETWEEN 1 AND 1048576 AND "
                  "length(CAST(chapter AS BLOB))<=2048 AND length(CAST(created AS BLOB))<=128 AND "
                  "length(CAST(color AS BLOB))<=256 AND length(CAST(style AS BLOB))<=256 AND "
                  "length(CAST(note AS BLOB))<=262144 AND length(CAST(chosen_start AS BLOB))<=16384 AND "
                  "length(CAST(chosen_end AS BLOB))<=16384 AND typeof(text)='text' AND typeof(chapter)='text' AND "
                  "typeof(note)='text'"),
          "invalid-database");
}

Highlight readDetail(QSqlQuery &q, const QString &key, const QString &id, int expectedBytes)
{
    check(expectedBytes > 0 && expectedBytes <= HighlightStore::maxFileBytes, "missing-highlight");
    q.bindValue(0, key);
    q.bindValue(1, profileBytes(id));
    check(q.exec() && q.next(), "invalid-highlight");
    const auto h = readHighlight(q);
    check(validHighlight(h) && q.value(13).toInt() == expectedBytes
                  && rowBytes(h, highlightKind) == expectedBytes,
          "invalid-highlight");
    q.finish();
    return h;
}

bool sameRange(const Highlight &a, const Highlight &b)
{
    return a.start == b.start && a.end == b.end && a.chosenStart == b.chosenStart
            && a.chosenEnd == b.chosenEnd && a.sentenceStartPolicy == b.sentenceStartPolicy
            && a.sentenceEndPolicy == b.sentenceEndPolicy;
}

using LegacyReader = std::function<QVector<Highlight>(const QString &, int)>;

struct Source
{
    QString key, folder;
    qint64 updated = 0;
    bool database = false;
};

// A moved or copied book can be read without editing its annotations. The
// last session remembers that path without moving the original copy's lists.
Source lastEdition(Connection &c, const AnnotationBook &book)
{
    if (!book.identity.startsWith("file://"))
        return {};
    QSqlQuery q(c.db);
    check(q.prepare(
                  "SELECT CAST(book AS BLOB),observed,CAST(fingerprint AS BLOB) FROM reading_sessions "
                  "WHERE identity=CAST(? AS TEXT) ORDER BY observed DESC,started DESC,rowid DESC LIMIT 1"),
          "invalid-database");
    q.addBindValue(profileBytes(book.identity));
    check(q.exec(), "invalid-database");
    if (q.next()) {
        const auto key = BookmarkStore::bookKey(book.identity, q.value(2).toByteArray());
        if (!key.isEmpty() && key == storage::profileText(q.value(0)))
            return { key, {}, q.value(1).toLongLong(), true };
    }
    check(!q.lastError().isValid(), "invalid-database");
    return {};
}

Source source(Connection &c, const AnnotationBook &book, int kind, const Source &last)
{
    const QString own = book.root + '/' + book.key;
    const QFileInfo ownFile(own + '/' + listName(kind) + ".json");
    check(!ownFile.isSymLink(), "invalid-metadata");
    if (ownFile.exists())
        return { book.key, own, ownFile.lastModified().toMSecsSinceEpoch(), false };
    if (!book.identity.startsWith("file://"))
        return {};
    Source best;
    QSqlQuery q(c.db);
    q.setForwardOnly(true);
    // An edit at a different path cannot make an old session here more recent.
    check(q.prepare(
                  "SELECT CAST(book AS BLOB),seen FROM ("
                  "SELECT lists.book,lists.updated AS seen FROM books JOIN lists ON lists.book=books.book "
                  "WHERE books.identity=CAST(? AS TEXT) AND lists.kind=? "
                  "UNION ALL SELECT book,? FROM lists WHERE book=? AND kind=?) "
                  "WHERE book<>? ORDER BY seen DESC,book LIMIT 1"),
          "invalid-database");
    q.addBindValue(storage::profileBytes(book.identity));
    q.addBindValue(kind);
    q.addBindValue(last.updated);
    q.addBindValue(last.key);
    q.addBindValue(kind);
    q.addBindValue(book.key);
    check(q.exec(), "invalid-database");
    if (q.next())
        best = { storage::profileText(q.value(0)), {}, q.value(1).toLongLong(), true };
    check(!q.lastError().isValid(), "invalid-database");
    q.finish();

    const auto folders = QDir(book.root).entryList(
            { "file-*" }, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name);
    if (folders.isEmpty())
        return best;
    QSqlQuery migrated(c.db);
    check(migrated.prepare("SELECT 1 FROM lists WHERE book=? AND kind=?"), "invalid-database");
    for (int i = 0; i < folders.size() && i < 10000; ++i) {
        if (folders[i] == book.key)
            continue;
        const QString folder = book.root + '/' + folders[i];
        const QFileInfo file(folder + '/' + listName(kind) + ".json");
        if (file.isSymLink() || !file.exists() || QFileInfo(folder + "/book.json").isSymLink())
            continue;
        const qint64 modified = file.lastModified().toMSecsSinceEpoch();
        if (!best.key.isEmpty() && modified <= best.updated)
            continue;
        // A legacy copy stays retired even if an older writer updates its timestamp.
        migrated.bindValue(0, folders[i]);
        migrated.bindValue(1, kind);
        check(migrated.exec(), "invalid-database");
        const bool imported = migrated.next();
        check(!migrated.lastError().isValid(), "invalid-database");
        migrated.finish();
        if (imported)
            continue;
        const auto metadata =
                storage::readJsonFile(folder + "/book.json", BookmarkStore::maxFileBytes);
        if (metadata.status != storage::ReadStatus::Ok
            || metadata.object.value("identity").toString() != book.identity)
            continue;
        best = { folders[i], folder, modified, false };
    }
    return best;
}

void metadata(const QString &folder)
{
    const auto read = storage::readJsonFile(folder + "/book.json", BookmarkStore::maxFileBytes);
    if (read.status == storage::ReadStatus::Missing)
        return;
    check(read.status == storage::ReadStatus::Ok, "invalid-metadata");
    check(read.object.value("version") == QJsonValue(1), "unsupported-format");
    const auto identity = read.object.value("identity").toString();
    const auto fingerprint = read.object.value("fingerprint");
    check(!identity.isEmpty() && read.object.value("title").isString() && fingerprint.isString()
                  && BookmarkStore::bookKey(identity, fingerprint.toString().toLatin1())
                          == QFileInfo(folder).fileName(),
          "invalid-metadata");
}

void ensureBook(Connection &c, const AnnotationBook &book, const LegacyReader &reader)
{
    QSqlQuery q(c.db);
    q.setForwardOnly(true);
    check(q.prepare("SELECT count(*) FROM lists WHERE book=?"), "invalid-database");
    q.addBindValue(book.key);
    check(q.exec() && q.next(), "invalid-database");
    const int existing = q.value(0).toInt();
    q.finish();
    if (existing == 2)
        return;
    check(existing == 0, "invalid-database");
    c.begin();
    // Another operation may have completed migration while this one waited.
    check(q.exec() && q.next(), "invalid-database");
    const int afterLock = q.value(0).toInt();
    q.finish();
    if (afterLock == 2) {
        c.commit();
        return;
    }
    check(afterLock == 0, "invalid-database");
    // A linked legacy directory may belong to another profile. Do not mark
    // either list as imported while its own source is inaccessible.
    const auto folder = book.root + '/' + book.key;
    check(!QFileInfo(book.root).isSymLink() && !QFileInfo(folder).isSymLink()
                  && !QFileInfo(folder + "/book.json").isSymLink(),
          "invalid-metadata");
    metadata(folder);
    putBook(c, book);
    const auto last = lastEdition(c, book);
    for (int kind : { bookmarkKind, highlightKind }) {
        const Source selected = source(c, book, kind, last);
        QVector<Highlight> rows;
        AnnotationDatabaseState state;
        if (selected.database)
            rows = readRows(c, selected.key, kind, &state);
        else if (!selected.folder.isEmpty()) {
            metadata(selected.folder);
            rows = reader(selected.folder, kind);
        }
        validate(rows, kind);
        state.rowBytes.clear();
        for (const auto &h : rows)
            state.rowBytes.insert(h.id, rowBytes(h, kind));
        const qint64 bytes = totalBytes(state.rowBytes, kind);
        check(bytes <= limit(kind), "storage-limit");
        QSqlQuery list(c.db);
        check(list.prepare("INSERT INTO lists VALUES(?,?,0,?,?,?,?)"), "database-write");
        list.addBindValue(book.key);
        list.addBindValue(kind);
        // Eager profile imports must keep the original source chronology.
        // Otherwise directory traversal order could select an older edition's
        // annotations when a changed sideloaded book adopts its saved data.
        list.addBindValue(!selected.database && selected.updated > 0
                                  ? selected.updated
                                  : QDateTime::currentMSecsSinceEpoch());
        list.addBindValue(sqlString(selected.key == book.key ? QString() : selected.key));
        list.addBindValue(rows.size());
        list.addBindValue(bytes);
        execute(list);
        QSqlQuery insert(c.db);
        prepareInsert(insert);
        for (int i = 0; i < rows.size(); ++i)
            insertRow(insert, book, kind, rows[i], i, state.rowBytes.value(rows[i].id));
        if (kind == bookmarkKind)
            writePins(c, book.key, rows);
    }
    c.commit();
}

QString pairingPrefix(const AnnotationBook &book, const AnnotationScope &scope)
{
    // These parts become a GLOB prefix. Neither can contain separators or wildcards.
    check(!scope.provider.isEmpty() && scope.provider.size() <= 32
                  && std::all_of(scope.provider.cbegin(), scope.provider.cend(),
                                 [](QChar c) { return c >= 'a' && c <= 'z'; })
                  && scope.accountDocumentHash.size() == 64
                  && std::all_of(
                          scope.accountDocumentHash.cbegin(), scope.accountDocumentHash.cend(),
                          [](QChar c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }),
          "invalid-scope");
    return scope.provider + ":" + book.key + ":" + scope.accountDocumentHash + ":";
}

void writePairings(Connection &c, const QString &prefix, const QJsonObject &records)
{
    QSqlQuery q(c.db);
    check(q.prepare(
                  "INSERT OR REPLACE INTO profile_state(name,format,revision,payload) VALUES(?,1,0,CAST(? AS TEXT))"),
          "database-write");
    for (auto it = records.constBegin(); it != records.constEnd(); ++it) {
        auto bytes = QJsonDocument(it.value().toObject()).toJson(QJsonDocument::Compact);
        check(bytes.size() <= 16384, "storage-limit");
        q.bindValue(0, prefix + it.key());
        q.bindValue(1, bytes);
        execute(q);
    }
}

void saveRows(const AnnotationBook &book, int kind, const QVector<Highlight> &rows,
              const QVector<Highlight> &previous, AnnotationDatabaseState *state)
{
    validate(rows, kind, true);
    QHash<QString, int> oldIndices;
    for (int i = 0; i < previous.size(); ++i)
        oldIndices.insert(previous[i].id, i);
    AnnotationDatabaseState next = *state;
    next.rowBytes.clear();
    check(state->ordinals.size() == previous.size(), "invalid-database");
    next.ordinals.clear();
    qint64 lastOrdinal = -1;
    bool appended = false, reordered = false;
    for (const auto &h : rows) {
        const int old = oldIndices.value(h.id, -1);
        if (old >= 0) {
            const auto ordinal = state->ordinals[old];
            if (appended || ordinal <= lastOrdinal) {
                reordered = true;
                break;
            }
            next.ordinals.append(ordinal);
            lastOrdinal = ordinal;
        } else {
            if (lastOrdinal == std::numeric_limits<qint64>::max()) {
                reordered = true;
                break;
            }
            appended = true;
            next.ordinals.append(++lastOrdinal);
        }
    }
    // Deleting preserves surviving values; appending uses the next value.
    // Reordering, insertion before an existing row, or exhausted integer space
    // requires a new sequence. Only rows whose values change are updated.
    if (reordered) {
        next.ordinals.clear();
        for (int i = 0; i < rows.size(); ++i)
            next.ordinals.append(i);
    }

    struct ChangedRow
    {
        int index;
        Highlight row;
    };

    QVector<ChangedRow> changed;
    QVector<int> moved;
    Connection c;
    c.open(book.root, book.database);
    c.begin();
    revision(c, book.key, kind, state->revision);
    QSqlQuery detail(c.db);
    if (kind == highlightKind)
        prepareDetail(detail);
    for (int i = 0; i < rows.size(); ++i) {
        const auto &h = rows[i];
        const int old = oldIndices.value(h.id, -1);
        if (old >= 0 && same(h, previous[old])) {
            check(state->rowBytes.contains(h.id), "invalid-database");
            next.rowBytes.insert(h.id, state->rowBytes.value(h.id));
            if (state->ordinals[old] != next.ordinals[i])
                moved.append(i);
        } else {
            auto full = h;
            if (!h.detailsLoaded) {
                check(kind == highlightKind && old >= 0 && sameRange(h, previous[old]),
                      "details-required");
                const auto stored = readDetail(detail, book.key, h.id, state->rowBytes.value(h.id));
                full.text = stored.text;
                full.chapter = stored.chapter;
                full.note = stored.note;
                full.detailsLoaded = true;
            }
            validate({ full }, kind);
            next.rowBytes.insert(h.id, rowBytes(full, kind));
            changed.append({ i, std::move(full) });
        }
    }
    const qint64 bytes = totalBytes(next.rowBytes, kind);
    check(bytes <= limit(kind), "storage-limit");
    QSqlQuery update(c.db);
    check(update.prepare(
                  "UPDATE lists SET revision=revision+1,updated=?,source_key='',row_count=?,bytes=? "
                  "WHERE book=? AND kind=? AND revision=?"),
          "database-write");
    update.addBindValue(QDateTime::currentMSecsSinceEpoch());
    update.addBindValue(rows.size());
    update.addBindValue(bytes);
    update.addBindValue(book.key);
    update.addBindValue(kind);
    update.addBindValue(state->revision);
    execute(update);
    check(update.numRowsAffected() == 1, "stale-annotations");
    putBook(c, book);
    QSqlQuery remove(c.db);
    check(remove.prepare("DELETE FROM entries WHERE book=? AND kind=? AND id=CAST(? AS TEXT)"),
          "database-write");
    for (const auto &h : previous)
        if (!next.rowBytes.contains(h.id)) {
            remove.bindValue(0, book.key);
            remove.bindValue(1, kind);
            remove.bindValue(2, profileBytes(h.id));
            execute(remove);
        }
    QSqlQuery insert(c.db);
    prepareInsert(insert);
    for (const auto &change : changed)
        insertRow(insert, book, kind, change.row, next.ordinals[change.index],
                  next.rowBytes.value(change.row.id));
    QSqlQuery reorder(c.db);
    check(reorder.prepare(
                  "UPDATE entries SET ordinal=? WHERE book=? AND kind=? AND id=CAST(? AS TEXT)"),
          "database-write");
    for (int i : moved) {
        reorder.bindValue(0, next.ordinals[i]);
        reorder.bindValue(1, book.key);
        reorder.bindValue(2, kind);
        reorder.bindValue(3, profileBytes(rows[i].id));
        execute(reorder);
    }
    if (kind == bookmarkKind)
        writePins(c, book.key, rows);
    if (!next.pairings.rows.isEmpty()) {
        writePairings(c, pairingPrefix(book, next.pairings.scope), next.pairings.rows);
        next.pairings = {};
    }
    c.commit();
    next.revision++;
    next.adoptedFrom.clear();
    *state = next;
}
} // namespace

// Each record identifies a row present on both sides at the last successful
// exchange. No credentials, quotations or notes go into the comparison data.
bool AnnotationDatabase::exchangeState(const AnnotationBook &book, const AnnotationScope &scope,
                                       QJsonObject *records, bool write)
{
    QString error;
    return guarded(&error, [&] {
        Connection c;
        c.open(book.root, book.database);
        c.begin();
        const auto prefix = pairingPrefix(book, scope);
        QSqlQuery q(c.db);
        if (!write) {
            check(q.prepare(
                          "SELECT substr(name,?),format,length(CAST(payload AS BLOB)),CAST(payload AS BLOB) FROM profile_state WHERE name GLOB ?"),
                  "invalid-database");
            q.addBindValue(int(prefix.size() + 1));
            q.addBindValue(prefix + "*");
            execute(q);
            while (q.next()) {
                check(q.value(1).toInt() == 1 && q.value(2).toInt() <= 16384
                              && records->size() < 8000,
                      "invalid-database");
                auto json = QJsonDocument::fromJson(q.value(3).toByteArray());
                check(json.isObject(), "invalid-database");
                records->insert(q.value(0).toString(), json.object());
            }
            check(!q.lastError().isValid(), "invalid-database");
            q.finish();
        } else {
            writePairings(c, prefix, *records);
        }
        c.commit();
    });
}

bool annotationDatabaseEnabled()
{
    const auto option = qgetenv("KOBALT_ANNOTATIONS_SQLITE");
    if (option == "0")
        return false;
    if (option == "1")
        return true;
    return KOBALT_SQLITE_ANNOTATIONS_DEFAULT != 0;
}

bool AnnotationDatabase::legacy(const QString &folder, QVector<Highlight> *rows, QString *error)
{
    HighlightStore store({}, "migration", {}, {});
    const bool ok = store.readFolder(folder, error);
    if (ok)
        *rows = store.highlights();
    return ok;
}

bool AnnotationDatabase::legacy(const QString &folder, QVector<Bookmark> *rows, QString *error)
{
    const auto read =
            storage::readJsonFile(folder + "/bookmarks.json", BookmarkStore::maxFileBytes);
    if (read.status == storage::ReadStatus::Missing) {
        rows->clear();
        return true;
    }
    if (read.status != storage::ReadStatus::Ok || read.object.value("version") != QJsonValue(1)
        || !read.object.value("bookmarks").isArray()) {
        if (error)
            *error = "invalid-or-unsupported-bookmarks";
        return false;
    }
    BookmarkStore store({}, "migration", {}, {});
    if (!store.readFolder(folder, error))
        return false;
    // Verify the complete list before publishing an import to SQLite.
    if (store.bookmarks().size() != read.object.value("bookmarks").toArray().size()) {
        if (error)
            *error = "invalid-bookmark";
        return false;
    }
    *rows = store.bookmarks();
    return true;
}

bool AnnotationDatabase::loadRows(const AnnotationBook &book, int requestedKind,
                                  QVector<Highlight> *rows, AnnotationDatabaseState *state,
                                  QString *error, bool compact)
{
    return guarded(error, [&] {
        Connection c;
        c.open(book.root, book.database);
        ensureBook(c, book, [&](const QString &folder, int kind) {
            QString problem;
            if (kind == highlightKind) {
                QVector<Highlight> loaded;
                if (!legacy(folder, &loaded, &problem))
                    throw Failure{ problem };
                return loaded;
            }
            QVector<Bookmark> loaded;
            if (!legacy(folder, &loaded, &problem))
                throw Failure{ problem };
            return normalized(loaded);
        });
        AnnotationDatabaseState loaded;
        c.beginRead();
        QHash<QString, int> corrected;
        auto result = readRows(c, book.key, requestedKind, &loaded, compact, &corrected);
        c.commit();
        if (!corrected.isEmpty())
            saveCorrectedSizes(c, book.key, loaded, corrected);
        *rows = std::move(result);
        *state = loaded;
    });
}

bool AnnotationDatabase::load(const AnnotationBook &book, QVector<Highlight> *rows,
                              AnnotationDatabaseState *state, QString *error)
{
    return loadRows(book, highlightKind, rows, state, error);
}

bool AnnotationDatabase::loadCompact(const AnnotationBook &book, QVector<Highlight> *rows,
                                     AnnotationDatabaseState *state, QString *error)
{
    return loadRows(book, highlightKind, rows, state, error, true);
}

bool AnnotationDatabase::details(const AnnotationBook &book, const QStringList &ids,
                                 const AnnotationDatabaseState &state, QVector<Highlight> *rows,
                                 QString *error)
{
    return guarded(error, [&] {
        check(ids.size() <= HighlightStore::maxHighlights, "storage-limit");
        Connection c;
        c.open(book.root, book.database);
        c.beginRead();
        revision(c, book.key, highlightKind, state.revision);
        QSqlQuery query(c.db);
        prepareDetail(query);
        QVector<Highlight> result;
        QSet<QString> seen;
        for (const auto &id : ids) {
            check(!seen.contains(id), "duplicate-highlight");
            seen.insert(id);
            result.append(readDetail(query, book.key, id, state.rowBytes.value(id)));
        }
        c.commit();
        *rows = std::move(result);
    });
}

bool AnnotationDatabase::excerpts(const AnnotationBook &book, const QStringList &ids,
                                  const AnnotationDatabaseState &state,
                                  QVector<HighlightExcerpt> *rows, QString *error)
{
    return guarded(error, [&] {
        check(ids.size() <= HighlightStore::maxHighlights, "storage-limit");
        QSet<QString> seen;
        for (const auto &id : ids) {
            check(!seen.contains(id), "duplicate-highlight");
            seen.insert(id);
            const int size = state.rowBytes.value(id);
            check(size > 0 && size <= HighlightStore::maxFileBytes, "missing-highlight");
        }
        Connection c;
        c.open(book.root, book.database);
        c.beginRead();
        revision(c, book.key, highlightKind, state.revision);
        QHash<QString, HighlightExcerpt> fetched;
        // Stay below older SQLite providers' bound-variable limit while doing
        // one projection query for an ordinary visible page of excerpts.
        for (int offset = 0; offset < ids.size(); offset += 128) {
            const int count = qMin(128, int(ids.size()) - offset);
            QStringList placeholders;
            for (int i = 0; i < count; ++i)
                placeholders.append("CAST(? AS TEXT)");
            QSqlQuery query(c.db);
            query.setForwardOnly(true);
            check(query.prepare(
                          "SELECT CAST(id AS BLOB),CAST(text AS BLOB),CAST(chapter AS BLOB),bytes,"
                          "length(CAST(text AS BLOB))+length(CAST(chapter AS BLOB))+length(CAST(note AS BLOB)),"
                          "CAST(note AS BLOB) "
                          "FROM entries WHERE book=? AND kind=1 AND id IN ("
                          + placeholders.join(',')
                          + ") AND "
                            "typeof(id)='text' AND length(CAST(id AS BLOB))<=512 AND "
                            "typeof(text)='text' AND typeof(chapter)='text' AND typeof(note)='text' AND "
                            "length(CAST(text AS BLOB)) BETWEEN 1 AND 1048576 AND length(CAST(chapter AS BLOB))<=2048 AND "
                            "length(CAST(note AS BLOB))<=262144 AND "
                            "length(CAST(text AS BLOB))+length(CAST(chapter AS BLOB))+length(CAST(note AS BLOB))<=bytes"),
                  "invalid-database");
            query.addBindValue(book.key);
            for (int i = 0; i < count; ++i)
                query.addBindValue(profileBytes(ids[offset + i]));
            check(query.exec(), "invalid-highlight");
            int received = 0;
            while (query.next()) {
                const auto id = storage::profileText(query.value(0));
                const int size = state.rowBytes.value(id);
                check(seen.contains(id) && !fetched.contains(id) && size > 0
                              && query.value(3).toLongLong() == size
                              && query.value(4).toLongLong() <= size,
                      "invalid-highlight");
                HighlightExcerpt row{ id, storage::profileText(query.value(1)),
                                      storage::profileText(query.value(2)),
                                      storage::profileText(query.value(5)) };
                check(!row.text.isEmpty() && row.text.size() <= HighlightStore::maxTextUnits
                              && row.chapter.size() <= 512
                              && row.note.size() <= HighlightStore::maxNoteUnits,
                      "invalid-highlight");
                fetched.insert(id, row);
                ++received;
            }
            check(!query.lastError().isValid() && received == count, "invalid-highlight");
        }
        QVector<HighlightExcerpt> result;
        for (const auto &id : ids)
            result.append(fetched.value(id));
        c.commit();
        *rows = std::move(result);
    });
}

bool AnnotationDatabase::load(const AnnotationBook &book, QVector<Bookmark> *rows,
                              AnnotationDatabaseState *state, QString *error)
{
    return guarded(error, [&] {
        // Both kinds share exactly the same migration gate.
        QVector<Highlight> result;
        AnnotationDatabaseState loaded;
        QString problem;
        if (!loadRows(book, bookmarkKind, &result, &loaded, &problem))
            throw Failure{ problem };
        QVector<Bookmark> bookmarks;
        for (const auto &h : result)
            bookmarks.append({ h.start, h.chapter, h.text, h.created, h.bookmarkName,
                               h.bookmarkIcon, h.id, h.bookmarkNoteReference });
        *rows = std::move(bookmarks);
        *state = loaded;
    });
}

bool AnnotationDatabase::save(const AnnotationBook &book, const QVector<Highlight> &rows,
                              const QVector<Highlight> &previous, AnnotationDatabaseState *state,
                              QString *error)
{
    return guarded(error, [&] { saveRows(book, highlightKind, rows, previous, state); });
}

bool AnnotationDatabase::save(const AnnotationBook &book, const QVector<Bookmark> &rows,
                              const QVector<Bookmark> &previous, AnnotationDatabaseState *state,
                              QString *error)
{
    return guarded(error, [&] {
        saveRows(book, bookmarkKind, normalized(rows), normalized(previous), state);
    });
}
} // namespace kobalt
