#include "battery_history.h"
#include "storage/reader_storage.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRunnable>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QUuid>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <utility>

namespace kobalt::nickel {
namespace {
using Period = BatteryUsage::Period;
constexpr auto hour = BatteryUsage::hour;
constexpr auto day = 24 * hour;

// Schema 1 was the short-lived JSON format. Import it only on first creation.
bool decode(const QJsonObject &object, BatteryUsage &history)
{
    if (object.value("schema").toInt() != 1)
        return false;
    const auto milliseconds = [](QJsonValue value, qint64 &result) {
        const auto ms = value.toDouble(-1);
        if (ms < 0 || ms > 1e14 || std::floor(ms) != ms)
            return false;
        result = qint64(ms);
        return true;
    };
    const auto points = [](QJsonValue value, double &result) {
        result = value.toInt(-1);
        return result >= 0 && result <= 100000000;
    };
    const auto period = [&](const char *key, Period &p) {
        const auto value = object.value(QLatin1String(key)).toObject();
        return milliseconds(value.value("ms"), p.milliseconds)
                && points(value.value("points"), p.points);
    };
    BatteryUsage saved;
    if (!period("reading", saved.reading) || !period("other", saved.other)
        || !period("standby", saved.standby) || !period("sleep", saved.sleep)
        || !points(object.value("mixed_points"), saved.mixedPoints)
        || !milliseconds(object.value("charging_ms"), saved.chargingMilliseconds))
        return false;
    if ((object.contains("home") && !period("home", saved.home))
        || (object.contains("built_in_reader") && !period("built_in_reader", saved.builtIn))
        || (object.contains("store") && !period("store", saved.store)))
        return false;
    const auto hours = object.value("hours");
    if (!hours.isUndefined() && !hours.isArray())
        return false;
    const auto bins = hours.toArray();
    if (bins.size() > BatteryUsage::retainedHours)
        return false;
    for (const auto &entry : bins) {
        const auto values = entry.toArray();
        BatteryUsage::Hour bin;
        if ((values.size() != 3 && values.size() != 4) || !milliseconds(values.at(0), bin.start)
            || bin.start % hour || !milliseconds(values.at(1), bin.observed) || !bin.observed
            || bin.observed > hour
            || (!saved.hours.isEmpty() && saved.hours.last().start >= bin.start))
            return false;
        if (values.size() == 4
            && (!milliseconds(values.at(3), bin.reading) || bin.reading > bin.observed))
            return false;
        bin.points = values.at(2).toDouble(-1);
        if (!(bin.points >= 0 && bin.points <= 100000000))
            return false;
        saved.hours.append(bin);
    }
    saved.separateStandby = saved.standby.milliseconds;
    history = saved;
    return true;
}

bool legacyHistory(const QString &directory, BatteryUsage &history)
{
    const auto data =
            storage::readJsonFile(directory + QStringLiteral("/battery-usage.json"), 64 * 1024);
    if (data.status == storage::ReadStatus::Missing) {
        history = {};
        return true;
    }
    return data.status == storage::ReadStatus::Ok && decode(data.object, history);
}

struct Activity
{
    const char *name;
    Period BatteryUsage::*field;
};

constexpr Activity activities[] = { { "kobalt", &BatteryUsage::reading },
                                    { "home", &BatteryUsage::home },
                                    { "built_in_reader", &BatteryUsage::builtIn },
                                    { "store", &BatteryUsage::store },
                                    { "other", &BatteryUsage::other },
                                    { "standby", &BatteryUsage::standby },
                                    { "sleep", &BatteryUsage::sleep },
                                    { "mixed", nullptr },
                                    { "charging", nullptr } };

QString activityName(BatteryTracker::State state)
{
    using State = BatteryTracker::State;
    switch (state) {
    case State::Reading:
        return QStringLiteral("reading");
    case State::Kobalt:
        return QStringLiteral("kobalt");
    case State::Home:
        return QStringLiteral("home");
    case State::BuiltIn:
        return QStringLiteral("built_in_reader");
    case State::Store:
        return QStringLiteral("store");
    case State::Sleep:
        return QStringLiteral("sleep");
    case State::Other:
        return QStringLiteral("other");
    }
    return {};
}

bool createTotals(QSqlQuery &q)
{
    return q.exec(
            "CREATE TABLE battery_totals(session TEXT NOT NULL, activity TEXT NOT NULL,"
            "elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms BETWEEN 0 AND 100000000000000),"
            "points REAL NOT NULL CHECK(points BETWEEN 0 AND 100000000),"
            "separate_ms INTEGER NOT NULL DEFAULT 0 CHECK(separate_ms BETWEEN 0 AND elapsed_ms),"
            "PRIMARY KEY(session,activity))");
}

bool createTables(QSqlDatabase &db)
{
    QSqlQuery q(db);
    return q.exec("PRAGMA application_id=1262633300") // KBAT
            && q.exec("PRAGMA user_version=3") && createTotals(q)
            && q.exec("CREATE TABLE battery_hourly(session TEXT NOT NULL,start_ms INTEGER NOT NULL,"
                      "observed_ms INTEGER NOT NULL CHECK(observed_ms BETWEEN 1 AND 3600000),"
                      "points REAL NOT NULL CHECK(points BETWEEN 0 AND 100000000),"
                      "reading_ms INTEGER CHECK(reading_ms BETWEEN 0 AND observed_ms),"
                      "PRIMARY KEY(session,start_ms))")
            && q.exec(
                    "CREATE TABLE battery_samples(session TEXT NOT NULL,sequence INTEGER NOT NULL,"
                    "utc_ms INTEGER NOT NULL,percent INTEGER NOT NULL CHECK(percent BETWEEN 0 AND 100),"
                    "activity TEXT NOT NULL,charging INTEGER NOT NULL CHECK(charging IN (0,1)),"
                    "gap INTEGER NOT NULL DEFAULT 0 CHECK(gap IN (0,1)),"
                    "PRIMARY KEY(session,sequence))")
            && q.exec("CREATE INDEX battery_samples_time ON battery_samples(utc_ms)");
}

int version(QSqlDatabase &db)
{
    QSqlQuery q(db);
    if (!q.exec("PRAGMA application_id") || !q.next() || q.value(0).toInt() != 1262633300
        || !q.exec("PRAGMA user_version") || !q.next())
        return 0;
    return q.value(0).toInt();
}

// Upgrade on the first write, inside the checkpoint transaction. Version 2
// cannot tell which screen was visible during its recorded standby time.
bool upgrade(QSqlDatabase &db)
{
    QSqlQuery q(db);
    return q.exec("ALTER TABLE battery_totals RENAME TO old_totals") && createTotals(q)
            && q.exec("INSERT INTO battery_totals SELECT session,activity,elapsed_ms,points,"
                      "CASE WHEN activity='standby' THEN elapsed_ms ELSE 0 END FROM old_totals")
            && q.exec("DROP TABLE old_totals")
            && q.exec(
                    "ALTER TABLE battery_samples ADD COLUMN gap INTEGER NOT NULL DEFAULT 0 CHECK(gap IN (0,1))")
            && q.exec("PRAGMA user_version=3");
}

// Each operation owns its Qt connection on the calling worker. Never open
// kobalt.sqlite or leave an open handle between batches.
bool transaction(const QString &path, bool create,
                 const std::function<bool(QSqlDatabase &, int)> &operation)
{
    const auto name = QStringLiteral("battery-") + QUuid::createUuid().toString();
    bool success = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=0");
        // A checkpoint usually changes two small rows. Keep their pages and
        // rollback records small without rebuilding existing databases.
        if (db.open() && (!create || QSqlQuery(db).exec("PRAGMA page_size=512"))
            && db.transaction()) {
            const int schema = create ? 3 : version(db);
            success = (schema == 2 || schema == 3) && (!create || createTables(db))
                    && operation(db, schema) && db.commit();
            if (!success)
                db.rollback();
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
    return success;
}

bool readSamples(QSqlDatabase &db, int schema, BatteryUsage &result)
{
    // Include the point before the window for a sleep that spans its edge.
    // The view crops again on each refresh, including within this UTC hour.
    const auto start = result.until - day;
    QSqlQuery q(db);
    if (!q.prepare(
                QStringLiteral(
                        "SELECT * FROM (SELECT session,sequence,utc_ms,percent,activity,charging,%1 FROM battery_samples "
                        "WHERE utc_ms<=? AND utc_ms>=COALESCE((SELECT MAX(p.utc_ms) FROM battery_samples p "
                        "WHERE p.utc_ms<? AND NOT EXISTS (SELECT 1 FROM battery_samples later "
                        "WHERE later.session=p.session AND later.sequence>p.sequence AND later.utc_ms<p.utc_ms)),?) "
                        "ORDER BY utc_ms DESC,session DESC,sequence DESC LIMIT 4096) "
                        "ORDER BY utc_ms,session,sequence")
                        .arg(schema == 2 ? QStringLiteral("0") : QStringLiteral("gap"))))
        return false;
    q.addBindValue(result.until);
    q.addBindValue(start);
    q.addBindValue(start);
    if (!q.exec())
        return false;
    using Interval = BatteryPoint::Interval;
    QHash<QString, qint64> latest;
    QString session;
    Interval interval = Interval::Unknown;
    while (q.next()) {
        const auto id = q.value(0).toString();
        const auto seq = q.value(1).toLongLong();
        const auto utc = q.value(2).toLongLong();
        const int percent = q.value(3).toInt();
        if (utc < 0 || percent < 0 || percent > 100)
            return false;
        // A backward clock correction supersedes the tail of that session.
        // Ignore the old readings even when their timestamps are later.
        if (seq < latest.value(id, seq))
            continue;
        latest.insert(id, seq);
        const auto preceding = id == session && !q.value(6).toBool() ? interval : Interval::Unknown;
        result.samples.append(BatteryPoint{ utc, percent, preceding, q.value(5).toBool() });
        session = id;
        interval =
                q.value(4).toString() == QLatin1String("sleep") ? Interval::Sleep : Interval::Awake;
    }
    return !q.lastError().isValid();
}

bool readPrevious(QSqlDatabase &db, int schema, const QString &session, BatteryUsage &result)
{
    QSqlQuery q(db);
    if (!q.prepare(QStringLiteral("SELECT activity,SUM(elapsed_ms),SUM(points),SUM(%1) "
                                  "FROM battery_totals WHERE session<>? GROUP BY activity")
                           .arg(schema == 2 ? QStringLiteral("elapsed_ms")
                                            : QStringLiteral("separate_ms"))))
        return false;
    q.addBindValue(session);
    if (!q.exec())
        return false;
    int count = 0;
    while (q.next()) {
        const auto key = q.value(0).toString();
        const auto ms = q.value(1).toLongLong();
        const double points = q.value(2).toDouble();
        if (key == QLatin1String("standby"))
            result.separateStandby = q.value(3).toLongLong();
        if (ms < 0 || ms > 100000000000000LL || points < 0 || points > 100000000)
            return false;
        for (const auto &activity : activities) {
            if (key != QLatin1String(activity.name))
                continue;
            if (activity.field)
                result.*activity.field = { ms, points };
            else if (key == QLatin1String("mixed"))
                result.mixedPoints = points;
            else
                result.chargingMilliseconds = ms;
            ++count;
            break;
        }
    }
    if (q.lastError().isValid() || (count && count != int(sizeof(activities) / sizeof(Activity))))
        return false;

    if (!q.prepare("SELECT start_ms,MIN(3600000,SUM(observed_ms)),SUM(points),"
                   "CASE WHEN COUNT(reading_ms)=COUNT(*) THEN MIN(3600000,SUM(reading_ms)) END "
                   "FROM battery_hourly WHERE session<>? AND start_ms<=? "
                   "GROUP BY start_ms ORDER BY start_ms DESC LIMIT ?"))
        return false;
    q.addBindValue(session);
    // Exclude future hours before LIMIT, so a corrected date cannot push
    // valid readings from the start of the month out of the result.
    result.until = QDateTime::currentMSecsSinceEpoch();
    q.addBindValue(result.until);
    q.addBindValue(int(BatteryUsage::retainedHours));
    if (!q.exec())
        return false;
    while (q.next()) {
        BatteryUsage::Hour bin{ q.value(0).toLongLong(), q.value(1).toLongLong(),
                                q.value(2).toDouble(), q.isNull(3) ? -1 : q.value(3).toLongLong() };
        if (bin.start < 0 || bin.start % hour || bin.observed <= 0 || bin.reading > bin.observed
            || !(bin.points >= 0))
            return false;
        result.hours.append(bin);
    }
    std::reverse(result.hours.begin(), result.hours.end());
    return !q.lastError().isValid() && readSamples(db, schema, result);
}

// On the first save of a new process, fold the last session into the archive.
// Only hours touched by that session need a new row.
bool archivePrevious(QSqlDatabase &db, const QString &session, bool &reconcile)
{
    QSqlQuery q(db);
    if (!q.exec("SELECT session FROM battery_totals WHERE session<>'' LIMIT 1"))
        return false;
    if (!q.next())
        return !q.lastError().isValid();
    if (q.value(0).toString() == session) {
        reconcile = true;
        return true;
    }
    q.finish();
    return q.exec("INSERT OR REPLACE INTO battery_totals "
                  "SELECT '',activity,SUM(elapsed_ms),SUM(points),SUM(separate_ms) FROM battery_totals GROUP BY activity")
            && q.exec("DELETE FROM battery_totals WHERE session<>''")
            && q.exec("INSERT OR REPLACE INTO battery_hourly "
                      "SELECT '',start_ms,MIN(3600000,SUM(observed_ms)),SUM(points),"
                      "CASE WHEN COUNT(reading_ms)=COUNT(*) THEN MIN(3600000,SUM(reading_ms)) END "
                      "FROM battery_hourly WHERE start_ms IN "
                      "(SELECT start_ms FROM battery_hourly WHERE session<>'') GROUP BY start_ms")
            && q.exec("DELETE FROM battery_hourly WHERE session<>''");
}

Period period(const BatteryUsage &usage, const Activity &activity)
{
    if (activity.field)
        return usage.*activity.field;
    return QLatin1String(activity.name) == QLatin1String("mixed")
            ? Period{ 0, usage.mixedPoints }
            : Period{ usage.chargingMilliseconds, 0 };
}

// After USB the host may have restored an older copy from the same session.
// Compare each retained row by primary key and value inside the transaction.
// On normal checkpoints there is no comparison query.
bool saveRow(QSqlQuery &write, QSqlQuery *existing, int columns)
{
    if (existing) {
        for (int i = 0; i < columns; ++i)
            existing->bindValue(i, write.boundValue(i));
        if (!existing->exec())
            return false;
        if (existing->next()) {
            existing->finish();
            return true;
        }
        if (existing->lastError().isValid())
            return false;
    }
    return write.exec();
}

bool saveUsage(QSqlDatabase &db, const QString &session, const BatteryUsage &usage,
               const BatteryUsage *last, qint64 cutoff, bool reconcile = false)
{
    QSqlQuery q(db), existing(db);
    if (reconcile
        && !existing.prepare(
                "SELECT 1 FROM battery_totals WHERE elapsed_ms=? AND points=? AND session=? AND activity=?"))
        return false;
    if (!q.prepare(
                last ? "UPDATE battery_totals SET elapsed_ms=?,points=? WHERE session=? AND activity=?"
                     : "INSERT OR REPLACE INTO battery_totals(elapsed_ms,points,session,activity,separate_ms) VALUES(?,?,?,?,?)"))
        return false;
    for (const auto &activity : activities) {
        const auto value = period(usage, activity);
        if (last) {
            const auto prior = period(*last, activity);
            if (value.milliseconds == prior.milliseconds && value.points == prior.points)
                continue;
        }
        q.bindValue(0, value.milliseconds);
        q.bindValue(1, value.points);
        q.bindValue(2, session);
        q.bindValue(3, QString::fromLatin1(activity.name));
        if (!last)
            q.bindValue(4, activity.field == &BatteryUsage::standby ? usage.separateStandby : 0);
        if (!saveRow(q, reconcile ? &existing : nullptr, 4) || (last && q.numRowsAffected() != 1))
            return false;
    }

    if (usage.hours.isEmpty())
        return true;
    // Updating an existing hour in place avoids rewriting its primary key.
    // Older Kobo SQLite versions do not support INSERT ... ON CONFLICT UPDATE.
    QSqlQuery insert(db);
    if (last
        && !q.prepare(
                "UPDATE battery_hourly SET observed_ms=?,points=?,reading_ms=? WHERE session=? AND start_ms=?"))
        return false;
    if (reconcile
        && !existing.prepare(
                "SELECT 1 FROM battery_hourly WHERE observed_ms=? AND points=? AND reading_ms IS ? AND session=? AND start_ms=?"))
        return false;
    bool prepared = false;
    for (const auto &bin : usage.hours) {
        if (bin.start < cutoff)
            continue;
        const auto save = [&](QSqlQuery &query) {
            query.bindValue(0, bin.observed);
            query.bindValue(1, bin.points);
            query.bindValue(2, bin.reading < 0 ? QVariant() : QVariant(bin.reading));
            query.bindValue(3, session);
            query.bindValue(4, bin.start);
            return saveRow(query, reconcile ? &existing : nullptr, 5);
        };
        if (last) {
            if (!save(q))
                return false;
            if (q.numRowsAffected())
                continue;
        }
        if (!prepared
            && !insert.prepare(
                    "INSERT OR REPLACE INTO battery_hourly(observed_ms,points,reading_ms,session,start_ms) VALUES(?,?,?,?,?)"))
            return false;
        prepared = true;
        if (!save(insert))
            return false;
    }
    return true;
}

bool saveSnapshot(QSqlDatabase &db, const QString &session,
                  const BatteryTracker::Snapshot &snapshot, const BatteryUsage *last, qint64 saved,
                  const BatteryUsage *legacy)
{
    const auto now = snapshot.usage.until;
    const auto cutoff = qMax<qint64>(0, now - 90 * day) / hour * hour;
    const auto earliest = qMax<qint64>(0, now - 30 * day);
    if (legacy
        && (legacy->duration() || legacy->used() || legacy->chargingMilliseconds
            || !legacy->hours.isEmpty())
        && !saveUsage(db, QStringLiteral(""), *legacy, nullptr, cutoff))
        return false;
    bool reconcile = false;
    if ((!last && !archivePrevious(db, session, reconcile))
        || !saveUsage(db, session, snapshot.usage, last, cutoff, reconcile))
        return false;
    QSqlQuery q(db), existing(db);
    if (reconcile && !snapshot.samples.isEmpty()
        && !existing.prepare(
                "SELECT 1 FROM battery_samples WHERE session=? AND sequence=? AND utc_ms=? AND percent=? AND activity=? AND charging=? AND gap=?"))
        return false;
    if (!snapshot.samples.isEmpty()
        && !q.prepare("INSERT OR REPLACE INTO battery_samples VALUES(?,?,?,?,?,?,?)"))
        return false;
    for (const auto &sample : snapshot.samples) {
        if (sample.sequence <= saved || sample.utc < earliest)
            continue;
        q.bindValue(0, session);
        q.bindValue(1, sample.sequence);
        q.bindValue(2, sample.utc);
        q.bindValue(3, sample.percent);
        q.bindValue(4, activityName(sample.state));
        q.bindValue(5, int(sample.charging));
        q.bindValue(6, int(sample.preceding == BatteryPoint::Interval::Unknown));
        if (!saveRow(q, reconcile ? &existing : nullptr, 7))
            return false;
    }
    // Keep retention work out of ordinary saves within a UTC day.
    if (last && last->until / day == now / day)
        return true;
    if (!q.prepare("DELETE FROM battery_hourly WHERE start_ms<?"))
        return false;
    q.addBindValue(cutoff);
    if (!q.exec() || !q.prepare("DELETE FROM battery_samples WHERE utc_ms<?"))
        return false;
    q.addBindValue(earliest);
    return q.exec();
}

struct HistoryJob final : QRunnable
{
    std::function<void()> work;

    void run() override { work(); }
};
} // namespace

BatteryHistory::BatteryHistory(QString path, Access permit)
    : directory(std::move(path)), session(QUuid::createUuid().toString()), access(std::move(permit))
{
    // Start on the first read or save. No expiry timer or timed retry.
    pool.setMaxThreadCount(1);
    pool.setExpiryTimeout(-1);
}

void BatteryHistory::consider(const BatteryTracker &tracker)
{
    const auto &sample = tracker.lastSample();
    const auto &status = sample.battery;
    if (sample.state == BatteryTracker::State::Sleep || sample.boot < 0 || sample.utc < 0
        || status.percent < 0 || status.percent > 100)
        return;
    const bool powered = status.charging || status.fullyCharged;
    if (lastAttempt < 0 || sample.boot < lastAttempt) {
        lastAttempt = sample.boot;
        lastPowered = powered;
        return;
    }
    // A disconnect between checkpoints makes the next connection eligible,
    // even if the last checkpoint was also on external power.
    if (!powered)
        lastPowered = false;
    const auto elapsed = sample.boot - lastAttempt;
    // Count time asleep, but never set an alarm. New external power and a
    // failed save can use the shorter interval.
    constexpr qint64 minute = 60000;
    const auto interval = retry || (powered && !lastPowered) ? 5 * minute : 15 * minute;
    if (busy || elapsed < interval || (!reload && tracker.revision() == saved))
        return;
    busy = true;
    lastAttempt = sample.boot;
    lastPowered = powered;
    auto *job = new HistoryJob;
    job->work = [this, request = requests->generation.load(), snapshot = capture(tracker)] {
        std::unique_lock<std::mutex> lock(database, std::try_to_lock);
        retry = !lock.owns_lock() || request != requests->generation
                || !access([&] { return request == requests->generation && write(snapshot); });
        busy = false;
    };
    pool.start(job);
}

void BatteryHistory::requestPrevious(BatteryHistoryReply reply)
{
    const auto request = requests->generation.load();
    // Refreshes in the same awake period share one read. A new period can
    // queue its own read even while a cancelled one is still finishing.
    const bool pending = requests->reply && requests->reading == request;
    requests->reply = std::move(reply);
    if (pending)
        return;
    requests->reading = request;
    auto *job = new HistoryJob;
    job->work = [this, request] {
        BatteryUsage usage;
        const bool available = request == requests->generation && previous(usage, request);
        if (request != requests->generation)
            return;
        qt::invoke(
                QCoreApplication::instance(),
                [state = requests, request, available, usage] {
                    if (request == state->generation) {
                        auto done = std::exchange(state->reply, {});
                        done(available, usage);
                    }
                },
                Qt::QueuedConnection);
    };
    pool.start(job);
}

bool BatteryHistory::previous(BatteryUsage &usage, unsigned request)
{
    mainthread::blocking("battery-history-read");
    std::unique_lock<std::mutex> lock(database, std::try_to_lock);
    if (!lock.owns_lock() || directory.isEmpty())
        return false;
    return access([&] {
        // Sleep or USB can revoke this request while storage admits the read.
        if (request != requests->generation)
            return false;
        const QString path = directory + QStringLiteral("/battery.sqlite");
        if (!QFileInfo::exists(path))
            return legacyHistory(directory, usage);
        BatteryUsage result;
        if (!transaction(path, false, [&](QSqlDatabase &db, int schema) {
                return readPrevious(db, schema, session, result);
            }))
            return false;
        usage = std::move(result);
        return true;
    });
}

bool BatteryHistory::finish(const BatteryTracker::Snapshot &snapshot,
                            const std::atomic_bool *cancelled)
{
    pause();
    std::lock_guard<std::mutex> lock(database);
    // Nickel may have taken over shutdown while a checkpoint held the lock.
    return (cancelled && *cancelled) || write(snapshot);
}

QJsonObject BatteryHistory::writeDiagnostics() const
{
    QJsonObject fields;
    fields["attempts"] = attempts.load();
    fields["failed"] = failed.load();
    fields["at_least_100_ms"] = slow.load();
    fields["last_us"] = double(lastUs.load());
    fields["max_us"] = double(maxUs.load());
    fields["total_us"] = double(totalUs.load());
    return fields;
}

bool BatteryHistory::write(const BatteryTracker::Snapshot &snapshot)
{
    mainthread::blocking("battery-history-write");
    const auto &usage = snapshot.usage;
    if (!usage.duration() && !usage.chargingMilliseconds && !usage.used())
        return true;
    if (directory.isEmpty())
        return false;

    QElapsedTimer timer;
    timer.start();
    const bool success = persist(snapshot);
    const auto us = timer.nsecsElapsed() / 1000;
    lastUs = us;
    totalUs += us;
    if (us > maxUs)
        maxUs = us;
    if (us >= 100000)
        ++slow;
    if (!success)
        ++failed;
    ++attempts;
    return success;
}

bool BatteryHistory::persist(const BatteryTracker::Snapshot &snapshot)
{
    const QString path = directory + QStringLiteral("/battery.sqlite");
    const bool create = !QFileInfo::exists(path);
    if (reload.exchange(false))
        saved = 0;
    if (create && saved) {
        // The file disappeared outside the USB handoff. Retry with all
        // retained observations instead of publishing a partial history.
        saved = 0;
        return false;
    }
    const auto previous = saved.load();
    QTemporaryFile staging(path + QStringLiteral(".XXXXXX"));
    BatteryUsage legacy;
    if (create) {
        if (!legacyHistory(directory, legacy) || !staging.open())
            return false;
        staging.close();
    }
    const bool committed = transaction(
            create ? staging.fileName() : path, create, [&](QSqlDatabase &db, int schema) {
                if (schema == 2 && !upgrade(db))
                    return false;
                return (previous && snapshot.revision <= previous)
                        || saveSnapshot(db, session, snapshot, previous ? &totals : nullptr,
                                        previous, create ? &legacy : nullptr);
            });
    if (!committed || (create && !staging.rename(path)))
        return false;
    if (create)
        staging.setAutoRemove(false);
    if (snapshot.revision > previous) {
        totals = snapshot.usage;
        totals.hours = {};
        saved = snapshot.revision;
    }
    return true;
}
} // namespace kobalt::nickel
