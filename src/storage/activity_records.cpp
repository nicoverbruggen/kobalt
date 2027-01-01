#include "activity_records.h"
#include "bookmark_store.h"
#include "profile_database.h"
#include "activity_days.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace kobalt {
namespace {
// No session reads for more than a month. A damaged row cannot make the
// per-hour and per-day loops over a session run for long.
constexpr qint64 dayMilliseconds = 86400000;
constexpr qint64 longestSession = 31 * dayMilliseconds;

qint64 clampedActive(qint64 milliseconds)
{
    return qBound<qint64>(0, milliseconds, longestSession);
}

// The columns are selected as BLOBs, so embedded NUL characters and a leading
// U+FEFF survive.
QString text(const QVariant &value)
{
    return storage::profileText(value);
}

// With no destination, one valid observation is enough to identify a modern session.
bool readHours(const QByteArray &payload, QMap<int, qint64> *result = nullptr)
{
    const auto hours = QJsonDocument::fromJson(payload).object();
    for (auto it = hours.begin(); it != hours.end(); ++it) {
        bool ok = false;
        const int hour = it.key().toInt(&ok);
        const double ms = it.value().toDouble(-1);
        if (ok && hour >= 0 && hour < 24 && ms > 0 && ms <= 31.0 * 86400000) {
            if (!result)
                return true;
            (*result)[hour] = qint64(ms);
        }
    }
    return result && !result->isEmpty();
}

bool readSessions(QSqlDatabase &db, ActivityRecords *records, bool overview, const QDate &today)
{
    QHash<QString, int> indices;
    QSqlQuery query(db);
    query.setForwardOnly(true);
    const QString fields =
            QStringLiteral("SELECT started,observed,active_ms,id,CAST(book AS BLOB),"
                           "CAST(identity AS BLOB),CAST(title AS BLOB),CAST(author AS BLOB)");
    const QString details = overview
            ? QString()
            : QStringLiteral(
                      ",CAST(source_key AS BLOB),CAST(start_position AS BLOB),CAST(end_position AS BLOB)");
    if (!query.exec(fields + details
                    + QStringLiteral(" FROM reading_sessions ORDER BY started,id")))
        return false;
    while (query.next()) {
        ActivitySession session;
        session.started = query.value(0).toLongLong();
        session.observed = query.value(1).toLongLong();
        session.milliseconds = clampedActive(query.value(2).toLongLong());
        indices.insert(query.value(3).toString(), records->sessions.size());
        session.book = text(query.value(4));
        session.identity = text(query.value(5));
        session.title = text(query.value(6));
        session.author = text(query.value(7));
        if (!overview) {
            session.sourceKey = text(query.value(8));
            session.startPosition = text(query.value(9));
            session.endPosition = text(query.value(10));
        }
        records->sessions.append(session);
    }
    if (query.lastError().isValid())
        return false;
    if (!query.exec(
                "SELECT name,CASE WHEN length(CAST(payload AS BLOB))<=2048 THEN payload END "
                "FROM profile_state WHERE name>='reading-hours:' AND name<'reading-hours;' AND format=1"))
        return false;
    const QDate month(today.year(), today.month(), 1);
    while (query.next()) {
        const auto parts = query.value(0).toString().split(':');
        if (parts.size() != 3)
            continue;
        const auto index = indices.constFind(parts[1]);
        if (index == indices.cend())
            continue;
        auto &session = records->sessions[index.value()];
        const auto date = QDate::fromString(parts[2], Qt::ISODate);
        if (!date.isValid())
            continue;
        if (overview) {
            using Observation = ActivitySession::Observation;
            const auto period = date == today       ? Observation::Today
                    : date >= month && date < today ? Observation::ThisMonth
                                                    : Observation::Other;
            if (period > session.overviewObservation && readHours(query.value(1).toByteArray()))
                session.overviewObservation = period;
            continue;
        }
        readHours(query.value(1).toByteArray(), &session.hours[date]);
        if (session.hours[date].isEmpty())
            session.hours.remove(date);
    }
    return !query.lastError().isValid();
}

// `reading-day:<ISO date>:<opening>` records, as the sleep widget reads them.
// A damaged record is skipped instead of failing the whole screen.
bool readDays(QSqlDatabase &db, const QString &excludeOpening, ActivityRecords *records,
              const QDate &first = {}, const QDate &last = {}, bool streakOnly = false)
{
    const QString prefix = QStringLiteral("reading-day:");
    QSqlQuery query(db);
    query.setForwardOnly(true);
    query.prepare("SELECT name,format,CASE WHEN length(CAST(payload AS BLOB))<=16384 THEN payload "
                  "END FROM profile_state WHERE name>=? AND name<?");
    query.addBindValue(prefix + first.toString(Qt::ISODate));
    query.addBindValue(prefix + last.toString(Qt::ISODate) + QChar(0xffff));
    if (!query.exec())
        return false;
    QString countedDay;
    while (query.next()) {
        const auto name = query.value(0).toString();
        // Once a day qualifies, later openings cannot change the streak.
        if (!countedDay.isEmpty() && name.startsWith(countedDay))
            continue;
        const auto parts = name.mid(prefix.size()).split(':');
        if (parts.size() != 2 || parts[1] == excludeOpening || query.value(1).toInt() != 1)
            continue;
        const auto date = QDate::fromString(parts[0], Qt::ISODate);
        const auto payload = QJsonDocument::fromJson(query.value(2).toByteArray()).object();
        const double milliseconds = payload.value("milliseconds").toDouble(-1);
        if (!date.isValid() || !std::isfinite(milliseconds) || milliseconds < 0
            || milliseconds > 9007199254740991.0)
            continue;
        records->days[date] += qint64(milliseconds);
        if (streakOnly && records->days.value(date) >= activity::readingDayMinimum)
            countedDay = prefix + parts[0] + ':';
        if (!payload.value("book").toString().isEmpty())
            records->recordedDays[date] += qint64(milliseconds);
    }
    return !query.lastError().isValid();
}

// A legacy interval can contribute at most 31 elapsed days starting at its opening.
// Widen UTC midnight by one day on each side to include all local UTC offsets,
// including on dates when local midnight did not exist.
bool readCaptionSessions(QSqlDatabase &db, const QDate &first, const QDate &last,
                         ActivityRecords *records)
{
    const QDate epoch(1970, 1, 1);
    const auto lower = (epoch.daysTo(first) - 1) * dayMilliseconds;
    const auto upper = (epoch.daysTo(last) + 2) * dayMilliseconds;
    QSqlQuery query(db);
    query.setForwardOnly(true);
    query.prepare(
            "SELECT s.rowid,s.started,s.observed,s.active_ms,h.name,"
            "CASE WHEN h.format=1 AND length(CAST(h.payload AS BLOB))<=2048 THEN h.payload END "
            "FROM reading_sessions s LEFT JOIN profile_state h ON "
            "h.name>='reading-hours:'||s.id||':' AND h.name<'reading-hours:'||s.id||';' "
            "WHERE s.started>=? AND s.started<? AND s.active_ms>0 AND s.active_ms>?-s.started "
            "ORDER BY s.started,s.rowid");
    query.addBindValue(lower - longestSession);
    query.addBindValue(upper);
    query.addBindValue(lower);
    if (!query.exec())
        return false;
    qint64 previous = 0;
    bool seen = false, modern = false;
    while (query.next()) {
        const auto row = query.value(0).toLongLong();
        const bool same = seen && row == previous;
        if (same && modern)
            continue;
        previous = row;
        seen = true;
        modern = false;
        if (!query.value(5).isNull()) {
            const auto parts = query.value(4).toString().split(':');
            modern = parts.size() == 3 && QDate::fromString(parts[2], Qt::ISODate).isValid()
                    && readHours(query.value(5).toByteArray());
        }
        if (same && modern)
            records->sessions.removeLast();
        if (!same && !modern) {
            ActivitySession session;
            session.started = query.value(1).toLongLong();
            session.observed = query.value(2).toLongLong();
            session.milliseconds = clampedActive(query.value(3).toLongLong());
            records->sessions.append(session);
        }
    }
    return !query.lastError().isValid();
}

bool readCaption(QSqlDatabase &db, const QString &excludeOpening, const QDate &today,
                 const QMap<QDate, qint64> &unsaved, ActivityRecords *records)
{
    // Start with one week. For longer streaks, read up to 16 weeks
    // at once to avoid two queries for every seven days.
    int days = 7;
    for (QDate last = today; last.isValid();) {
        const QDate first = last.addDays(1 - days);
        days = qMin(112, days * 4);
        ActivityRecords window;
        if (!readDays(db, excludeOpening, &window, first, last, last != today))
            return false;
        // Only today's time is displayed. Older estimates can extend a
        // streak, but cannot undo a day that already meets the minimum.
        bool needSessions = last == today;
        for (auto date = last; !needSessions && date >= first; date = date.addDays(-1))
            needSessions =
                    window.days.value(date) + unsaved.value(date) < activity::readingDayMinimum;
        if (needSessions && !readCaptionSessions(db, first, last, &window))
            return false;
        const auto totals = activity::readingDays(window, last, {});
        for (auto date = last; date >= first; date = date.addDays(-1)) {
            const auto time = totals.value(date);
            records->days.insert(date, time);
            if (date != today && time + unsaved.value(date) < activity::readingDayMinimum)
                return true;
        }
        last = first.addDays(-1);
    }
    return true;
}

bool readBooks(QSqlDatabase &db, ActivityRecords *records)
{
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.exec(
                "SELECT identity,CASE WHEN length(CAST(payload AS BLOB))<=16384 THEN payload END "
                "FROM book_state WHERE format=1"))
        return false;
    while (query.next()) {
        const auto identity = query.value(0).toString();
        const auto state = QJsonDocument::fromJson(query.value(1).toByteArray()).object();
        if (identity.startsWith("file://")) {
            const auto key = BookmarkStore::bookKey(
                    identity,
                    state.value(state.value("uses_document_key").toBool() ? "document_fingerprint"
                                                                          : "fingerprint")
                            .toString()
                            .toLatin1());
            if (!key.isEmpty())
                records->progressBooks.insert(identity, key);
        }
        if (state.contains("percent"))
            records->percent.insert(identity, qBound(0, state.value("percent").toInt(), 100));
        if (!state.value("finished_position").toString().isEmpty())
            records->finished.insert(identity);
    }
    return true;
}

// The book keys hidden from Activity's lists, in one small profile record.
const QString hiddenRecord = QStringLiteral("activity-hidden-books");

// False when the query fails. `writable` is false for a record this build
// cannot read, damaged or newer: it hides nothing and is never rewritten.
bool readHidden(QSqlDatabase &db, QSet<QString> *hidden, bool *writable = nullptr)
{
    QSqlQuery query(db);
    query.prepare("SELECT format,CASE WHEN length(CAST(payload AS BLOB))<=65536 THEN payload END "
                  "FROM profile_state WHERE name=?");
    query.addBindValue(hiddenRecord);
    if (!query.exec())
        return false;
    bool readable = true;
    if (query.next()) {
        const auto document = QJsonDocument::fromJson(query.value(1).toByteArray());
        const auto books = document.object().value("books");
        readable = query.value(0).toInt() == 1 && document.isObject() && books.isArray();
        if (readable) {
            for (const auto &book : books.toArray()) {
                if (!book.isString()) {
                    readable = false;
                    hidden->clear();
                    break;
                }
                hidden->insert(book.toString());
            }
        }
    }
    if (writable)
        *writable = readable;
    return true;
}

bool writeHidden(QSqlDatabase &db, const QSet<QString> &hidden)
{
    QSqlQuery query(db);
    if (hidden.isEmpty()) {
        query.prepare("DELETE FROM profile_state WHERE name=?");
        query.addBindValue(hiddenRecord);
        return query.exec();
    }
    auto books = hidden.values();
    std::sort(books.begin(), books.end());
    // Qt 5.2's QJsonObject has no initializer-list constructor.
    QJsonObject object;
    object.insert("books", QJsonArray::fromStringList(books));
    const auto payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (payload.size() > 65536)
        return false;
    query.prepare("INSERT OR REPLACE INTO profile_state(name,format,revision,payload) "
                  "VALUES(?,1,0,CAST(? AS TEXT))");
    query.addBindValue(hiddenRecord);
    query.addBindValue(payload);
    return query.exec();
}

// A session's active time by local date, counted back from its last
// observation and split at midnight. This matches the reader's daily totals
// for continuous reading. A session that went on after a short sleep keeps no
// record of its separate stretches, so its split is an estimate there.
void addByDate(QMap<QString, qint64> &dates, qint64 started, qint64 observed, qint64 active)
{
    const qint64 end = qMax(started, observed);
    qint64 cursor = end - qMax<qint64>(0, active);
    while (cursor < end) {
        const auto date = QDateTime::fromMSecsSinceEpoch(cursor).date();
        const qint64 next = QDateTime(date.addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
        // Calendar boundaries, rather than 24-hour steps, keep DST days right.
        const qint64 stop = next > cursor ? qMin(end, next) : end;
        dates[date.toString(Qt::ISODate)] += stop - cursor;
        cursor = stop;
    }
}

// Takes a deleted book's time out of a date's daily totals. The totals do not
// name their book, so the date's sum drops by `removed`, but never below the
// time of the sessions that remain on that date: a date from before daily
// totals existed has no total for the deleted session. The open opening's
// total is never changed; a total that reaches zero is deleted.
bool reduceDay(QSqlDatabase &db, const QString &date, qint64 removed, qint64 remaining,
               const QString &keepOpening, const QString &book, qint64 maximumRemaining)
{
    const QString prefix = "reading-day:" + date + ':';
    QSqlQuery query(db);
    query.prepare("SELECT name,format,CASE WHEN length(CAST(payload AS BLOB))<=16384 THEN payload "
                  "END FROM profile_state WHERE name>=? AND name<? ORDER BY name");
    query.addBindValue(prefix);
    query.addBindValue(prefix + QChar(0xffff));
    if (!query.exec())
        return false;

    struct Total
    {
        QString name;
        QJsonObject payload;
        qint64 milliseconds;
    };

    QVector<Total> totals;
    QStringList owned;
    qint64 sum = 0;
    while (query.next()) {
        if (query.value(1).toInt() != 1)
            continue;
        const auto payload = QJsonDocument::fromJson(query.value(2).toByteArray()).object();
        const double value = payload.value("milliseconds").toDouble(-1);
        if (!std::isfinite(value) || value <= 0 || value > 9007199254740991.0)
            continue;
        const auto name = query.value(0).toString();
        const auto owner = payload.value("book").toString();
        if (!owner.isEmpty()) {
            if (owner == book && name.mid(prefix.size()) != keepOpening)
                owned.append(name);
            continue;
        }
        sum += qint64(value);
        if (name.mid(prefix.size()) != keepOpening)
            totals.append({ name, payload, qint64(value) });
    }
    for (const auto &name : owned) {
        QSqlQuery write(db);
        write.prepare("DELETE FROM profile_state WHERE name=?");
        write.addBindValue(name);
        if (!write.exec())
            return false;
    }
    const auto estimatedRemaining = qMax(sum - removed, qMin(sum, remaining));
    qint64 take = sum - qMin(estimatedRemaining, maximumRemaining);
    for (auto &total : totals) {
        if (take <= 0)
            break;
        const qint64 taken = qMin(take, total.milliseconds);
        take -= taken;
        QSqlQuery write(db);
        if (taken == total.milliseconds) {
            write.prepare("DELETE FROM profile_state WHERE name=?");
            write.addBindValue(total.name);
        } else {
            total.payload["milliseconds"] = double(total.milliseconds - taken);
            write.prepare("UPDATE profile_state SET payload=CAST(? AS TEXT) WHERE name=?");
            write.addBindValue(QJsonDocument(total.payload).toJson(QJsonDocument::Compact));
            write.addBindValue(total.name);
        }
        if (!write.exec())
            return false;
    }
    return true;
}

bool readWordCounts(QSqlDatabase &db, const QDate &weekStart, ActivityRecords *records)
{
    QSqlQuery query(db);
    query.setForwardOnly(true);
    // looked_up >= created, so the lookup index covers every new word.
    // Check creation time too, since an older word can be looked up again.
    if (!query.prepare("SELECT (SELECT COUNT(*) FROM saved_words),"
                       "(SELECT COUNT(*) FROM saved_words WHERE looked_up>=? AND created>=?)"))
        return false;
    const auto monday = QDateTime(weekStart, QTime(0, 0)).toMSecsSinceEpoch();
    query.addBindValue(monday);
    query.addBindValue(monday);
    if (!query.exec() || !query.next())
        return false;
    records->words = query.value(0).toLongLong();
    records->wordsThisWeek = query.value(1).toLongLong();
    return true;
}
} // namespace

ActivityRecordStore::ActivityRecordStore(QString directory, QObject *parent)
    : QObject(parent), directory(std::move(directory))
{
}

// An idle writer closes without waiting.
ActivityRecordStore::~ActivityRecordStore() = default;

bool ActivityRecordStore::read(const QString &directory, const QString &excludeOpening,
                               const QDate &date, ActivityRecords *records, Scope scope,
                               const QMap<QDate, qint64> &unsaved)
{
    ActivityRecords result;
    const bool ok = storage::profileTransaction(directory, [&](QSqlDatabase &db) {
        if (scope == Scope::Caption)
            return readCaption(db, excludeOpening, date, unsaved, &result);
        const bool overview = scope == Scope::Overview;
        return readSessions(db, &result, overview, date) && readDays(db, excludeOpening, &result)
                && readBooks(db, &result) && readWordCounts(db, activity::weekStart(date), &result)
                && (overview || readHidden(db, &result.hidden));
    });
    if (!ok) {
        diagnostic("activity-read-failed", {}, DiagnosticSeverity::Warning);
        return false;
    }
    *records = std::move(result);
    return true;
}

bool ActivityRecordStore::remove(const QString &directory, const QString &book,
                                 const QString &keepOpening)
{
    const bool ok = storage::profileTransaction(directory, [&](QSqlDatabase &db) {
        // Every session's time by date: the deleted book's, and the rest
        // that each date keeps.
        QSqlQuery sessions(db);
        sessions.setForwardOnly(true);
        if (!sessions.exec(
                    "SELECT CAST(s.book AS BLOB),s.started,s.observed,s.active_ms,h.name "
                    "FROM reading_sessions s LEFT JOIN profile_state h ON "
                    "h.name>=('reading-hours:'||s.id||':') AND h.name<('reading-hours:'||s.id||';')"))
            return false;
        QMap<QString, qint64> removed, remaining;
        QSet<QString> recordedDates, overnightDates;
        QStringList hourRecords;
        const auto key = book.toUtf8();
        while (sessions.next()) {
            const bool deleting = sessions.value(0).toByteArray() == key;
            if (sessions.value(4).isNull()) {
                if (deleting) {
                    const auto first =
                            QDateTime::fromMSecsSinceEpoch(sessions.value(1).toLongLong()).date();
                    const auto last =
                            QDateTime::fromMSecsSinceEpoch(sessions.value(2).toLongLong()).date();
                    if (first < last) {
                        // Only visit dates with saved totals, even if a device clock jumped years.
                        QSqlQuery days(db);
                        days.prepare("SELECT name FROM profile_state WHERE name>=? AND name<?");
                        days.addBindValue("reading-day:" + first.toString(Qt::ISODate) + ':');
                        days.addBindValue("reading-day:" + last.toString(Qt::ISODate) + ';');
                        if (!days.exec())
                            return false;
                        while (days.next())
                            overnightDates.insert(days.value(0).toString().section(':', 1, 1));
                    }
                }
                addByDate(deleting ? removed : remaining, sessions.value(1).toLongLong(),
                          sessions.value(2).toLongLong(),
                          clampedActive(sessions.value(3).toLongLong()));
            } else if (deleting) {
                const auto name = sessions.value(4).toString();
                hourRecords.append(name);
                recordedDates.insert(name.section(':', -1));
            }
        }
        for (const auto &name : hourRecords) {
            QSqlQuery erase(db);
            erase.prepare("DELETE FROM profile_state WHERE name=?");
            erase.addBindValue(name);
            if (!erase.exec())
                return false;
        }
        QSqlQuery remove(db);
        remove.prepare("DELETE FROM reading_sessions WHERE book=CAST(? AS TEXT)");
        remove.addBindValue(key);
        if (!remove.exec())
            return false;
        for (auto it = removed.cbegin(); it != removed.cend(); ++it)
            recordedDates.insert(it.key());
        recordedDates.unite(overnightDates);
        for (const auto &date : recordedDates) {
            qint64 maximumRemaining = std::numeric_limits<qint64>::max();
            if (overnightDates.contains(date)) {
                const auto day = QDate::fromString(date, Qt::ISODate);
                QSqlQuery others(db);
                others.prepare(
                        "SELECT s.active_ms FROM reading_sessions s WHERE s.started<? AND s.observed>=? "
                        "AND NOT EXISTS (SELECT 1 FROM profile_state h WHERE h.format=1 AND "
                        "h.name>=('reading-hours:'||s.id||':') AND h.name<('reading-hours:'||s.id||';'))");
                others.addBindValue(QDateTime(day.addDays(1), QTime(0, 0)).toMSecsSinceEpoch());
                others.addBindValue(QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch());
                if (!others.exec())
                    return false;
                // A survivor with hourly records already owns its daily totals. Only
                // older sessions can account for any of the anonymous time left.
                maximumRemaining = 0;
                while (others.next())
                    maximumRemaining += clampedActive(others.value(0).toLongLong());
            }
            if (!reduceDay(db, date, removed.value(date), remaining.value(date), keepOpening, book,
                           maximumRemaining))
                return false;
        }
        QSet<QString> hidden;
        bool writable = false;
        if (!readHidden(db, &hidden, &writable))
            return false;
        return !writable || !hidden.remove(book) || writeHidden(db, hidden);
    });
    diagnostic("activity-book-removed", { { "ok", ok } },
               ok ? DiagnosticSeverity::Activity : DiagnosticSeverity::Warning);
    return ok;
}

void ActivityRecordStore::post(std::function<bool()> work, Done done)
{
    QPointer<ActivityRecordStore> guard(this);
    writer.post(std::move(work), [guard, done](bool ok) {
        qt::invoke(
                guard.data(),
                [guard, done, ok] {
                    if (guard && done)
                        done(ok);
                },
                Qt::QueuedConnection);
    });
}

void ActivityRecordStore::hide(const QString &book, bool hidden, Done done)
{
    post(
            [directory = directory, book, hidden] {
                return storage::profileTransaction(directory, [&](QSqlDatabase &db) {
                    QSet<QString> books;
                    bool writable = false;
                    if (!readHidden(db, &books, &writable) || !writable)
                        return false;
                    if (hidden ? books.contains(book) : !books.contains(book))
                        return true;
                    if (hidden)
                        books.insert(book);
                    else
                        books.remove(book);
                    return writeHidden(db, books);
                });
            },
            std::move(done));
}

void ActivityRecordStore::remove(const QString &book, const QString &keepOpening, Done done)
{
    post([directory = directory, book,
          keepOpening] { return remove(directory, book, keepOpening); },
         std::move(done));
}

void ActivityRecordStore::load(const QString &excludeOpening, const QDate &date, Prepare prepare,
                               Loaded loaded, Scope scope, const QMap<QDate, qint64> &unsaved)
{
    const auto ticket = ++generation;
    auto result = std::make_shared<ActivityRecords>();
    QPointer<ActivityRecordStore> guard(this);
    writer.post(
            [directory = directory, excludeOpening, date, result, prepare, scope, unsaved] {
                if (!read(directory, excludeOpening, date, result.get(), scope, unsaved))
                    return false;
                if (prepare)
                    prepare(*result);
                return true;
            },
            [guard, ticket, result, loaded](bool ok) {
                qt::invoke(
                        guard.data(),
                        [guard, ticket, result, loaded, ok] {
                            if (guard && guard->generation == ticket)
                                loaded(ok, ok ? std::move(*result) : ActivityRecords{});
                        },
                        Qt::QueuedConnection);
            });
}
} // namespace kobalt
