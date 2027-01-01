#include "hosts/kobo/common/battery_tracker.h"
#include "hosts/kobo/common/battery_gauge.h"
#include "hosts/kobo/common/battery_history.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "support/diagnostics.h"
#include <QJsonArray>
#include <QSemaphore>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include "check.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QTemporaryDir>

namespace {
using Tracker = kobalt::nickel::BatteryTracker;
using State = Tracker::State;
using namespace kobalt;
using History = nickel::BatteryHistory;

bool allow(const History::Operation &op)
{
    return op();
}

bool reload(const QString &path, BatteryUsage &usage)
{
    return History(path, allow).previous(usage);
}

// Inspect only the isolated test database, between closed connections.
qint64 sql(const QString &path, const QString &statement)
{
    qint64 value = 0;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "battery-test");
        db.setDatabaseName(path + "/battery.sqlite");
        require(db.open(), "Cannot open battery fixture");
        QSqlQuery q(db);
        require(q.exec(statement), "Invalid fixture query");
        if (q.isSelect()) {
            require(q.next(), "Missing query result");
            value = q.value(0).toLongLong();
        }
    }
    QSqlDatabase::removeDatabase("battery-test");
    return value;
}

void batteryOnly()
{
    QTemporaryDir directory;
    require(directory.isValid(), "No profile");
    const auto path = directory.path();
    Tracker tracker;
    tracker.observe({ { 80 }, 0, 0, State::Home, 0 });
    tracker.observe({ { 79 }, 3000, 3000, State::Reading, 3000 });
    const auto debug = tracker.diagnosticFields();
    require(!debug.contains("wifi_enabled") && !debug.contains("bluetooth_enabled")
                    && !debug.contains("frontlight_percent"),
            "Battery diagnostics recorded radio or light state");
    require(History(path, allow).finish(tracker.snapshot())
                    && sql(path,
                           "SELECT COUNT(*) FROM sqlite_master WHERE name='battery_conditions'")
                            == 0,
            "Default save created a conditions table");
    BatteryUsage previous;
    require(reload(path, previous) && previous.duration() == 3000 && previous.used() == 1,
            "Missing battery history");
}

void chargeGauge()
{
    QTemporaryDir root;
    require(root.isValid(), "No supply folder");
    const auto path = root.path() + "/test_bat/";
    require(QDir().mkpath(path), "Cannot create battery fixture");
    const auto write = [&](const char *name, QByteArray value) {
        QFile file(path + name);
        require(file.open(QIODevice::WriteOnly) && file.write(value) == value.size(),
                "Write gauge");
    };
    write("type", "Battery\n");
    require(!nickel::BatteryGauge("spaBW", root.path()).sample().valid(),
            "Missing charge counters");
    write("charge_full", "1429000\n");
    write("charge_now", "1376000\n");
    for (const auto *product :
         { "spaBW", "spaKoboBW", "spaColour", "spaKoboColour", "monza", "monzaKobo" })
        require(nickel::BatteryGauge(product, root.path()).sample().valid(),
                "Missing charge on a supported Kobo");
    for (const auto *product : { "io", "europa", "condor", "cadmus", "goldfinch", "spaTolinoColour",
                                 "spaBWTolino", "monzaTolino", "monzaUnknown", "" })
        require(!nickel::BatteryGauge(product, root.path()).sample().valid(),
                "Unexpected fractional tracking on another model");
    nickel::BatteryGauge gauge("spaBW", root.path());
    Tracker tracker;
    constexpr qint64 hour = BatteryUsage::hour;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    tracker.observe({ { 96 }, 0, 0, State::Reading, now - hour, gauge.sample() });
    write("charge_now", "1375000");
    tracker.observe({ { 96 }, 60000, 45000, State::Reading, now - hour + 60000, gauge.sample() });
    require(qAbs(tracker.sessionUsage().reading.points - 100. / 1429) < 1e-8,
            "Lost fractional drain");
    write("charge_now", "1376000");
    tracker.observe({ { 96 }, 90000, 75000, State::Reading, now - hour + 90000, gauge.sample() });
    write("charge_now", "1350000");
    tracker.observe({ { 94 }, hour, hour - 804000, State::Home, now, gauge.sample() });
    const auto usage = tracker.sessionUsage();
    require(usage.reading.milliseconds == hour && usage.standby.milliseconds == 804000
                    && usage.duration() == hour && usage.mixedPoints == 0
                    && qAbs(usage.used() - 2600. / 1429) < 1e-8,
            "Gauge rebound or double counting");
    BatteryUsage previous;
    require(History(root.path(), allow).finish(tracker.snapshot()) && reload(root.path(), previous)
                    && qAbs(previous.reading.points - usage.used()) < 1e-8
                    && previous.duration() == hour,
            "Fractional drain lost after restart");

    write("charge_now", "not a number");
    tracker.observe(
            { { 93 }, hour + 1000, hour - 803000, State::Home, now + 1000, gauge.sample() });
    require(tracker.sessionUsage().home.points == 1, "No percentage fallback");
    write("charge_now", "1330000");
    tracker.observe(
            { { 93 }, hour + 2000, hour - 802000, State::Home, now + 2000, gauge.sample() });
    write("charge_now", "1000");
    tracker.observe(
            { { 92 }, hour + 3000, hour - 801000, State::Home, now + 3000, gauge.sample() });
    // Nickel fell four points. Recover only the difference from the earlier
    // fractional reading, never the counter's jump to nearly empty.
    require(qAbs(tracker.sessionUsage().home.points - (4. - usage.used())) < 1e-8
                    && qAbs(tracker.sessionUsage().used() - 4.) < 1e-8,
            "Counter reset must recover exactly the remaining percentage drop");
    Tracker fallback;
    fallback.observe({ { 80 }, 0, 0, State::Home, 0, { 800000, 1000000 } });
    fallback.observe({ { 80 }, 100, 100, State::Home, 100, { 795000, 1000000 } });
    fallback.observe({ { 79 }, 200, 200, State::Home, 200 });
    require(fallback.sessionUsage().used() == 1, "Replayed partial drain on gauge failure");
    fallback.observe({ { 79 }, 300, 300, State::Home, 300, { 790000, 1000000 } });
    fallback.observe({ { 78 }, 400, 400, State::Home, 400, { 790000, 1000000 } });
    fallback.observe({ { 78 }, 500, 500, State::Home, 500, { 780000, 1000000 } });
    require(fallback.sessionUsage().used() == 2, "Stuck gauge lost or replayed a drop");
    fallback.observe({ { 78, true }, 600, 600, State::Home, 600, { 780000, 1000000 } });
    fallback.observe({ { 81 }, 700, 700, State::Home, 700, { 810000, 1000000 } });
    fallback.observe({ { 81 }, 800, 800, State::Home, 800, { 805000, 1000000 } });
    require(fallback.sessionUsage().used() == 2.5, "Gauge did not recover after plugging in");
    // The percentage can catch up with the counter while it is missing.
    for (int level : { 80, 79 }) {
        Tracker rebound;
        rebound.observe({ { 80 }, 0, 0, State::Reading, 0, { 800000, 1000000 } });
        rebound.observe({ { 80 }, 60000, 60000, State::Sleep, 60000, { 795000, 1000000 } });
        rebound.observe({ { level }, 120000, 61000, State::Reading, 120000 });
        rebound.observe({ { level }, 180000, 121000, State::Reading, 180000, { 800000, 1000000 } });
        rebound.observe({ { level }, 240000, 181000, State::Reading, 240000, { 795000, 1000000 } });
        require(rebound.sessionUsage().used() == (level == 80 ? 0.5 : 1.0),
                "Counted a rebound twice after a missing charge counter");
        rebound.observe({ { 79 }, 300000, 241000, State::Reading, 300000, { 790000, 1000000 } });
        require(rebound.sessionUsage().used() == 1, "Replayed or lost drain after gauge recovery");
        rebound.observe({ { 79 }, 360000, 301000, State::Reading, 360000, { 787500, 1000000 } });
        require(rebound.sessionUsage().used() == 1.25, "Lost the first new fractional drop");
        rebound.observe({ { 79 }, 420000, 361000, State::Reading, 420000 });
        rebound.observe({ { 79 }, 480000, 421000, State::Reading, 480000, { 948000, 1200000 } });
        rebound.observe({ { 79 }, 540000, 481000, State::Reading, 540000, { 945000, 1200000 } });
        require(rebound.sessionUsage().used() == 1.5, "Reused a minimum from a different capacity");
    }
    Tracker recovered;
    recovered.observe({ { 80 }, 0, 0, State::Reading, 0, { 800000, 1000000 } });
    recovered.observe({ { 79 }, 60000, 60000, State::Reading, 60000 });
    recovered.observe({ { 79 }, 120000, 120000, State::Reading, 120000, { 790000, 1000000 } });
    recovered.observe({ { 79 }, 180000, 180000, State::Reading, 180000, { 787500, 1000000 } });
    require(recovered.sessionUsage().used() == 1.25, "Discounted the fallback twice");
    // A missing sample must not erase a shortfall if the counter later stalls.
    for (const int remaining : { 795000, 799000 }) {
        for (const int drop : { 0, 1000, 5000, 9000 }) {
            Tracker stalled;
            const Tracker::Charge charge{ remaining, 1000000 };
            stalled.observe({ { 80 }, 0, 0, State::Reading, 0, { 800000, 1000000 } });
            stalled.observe({ { 79 }, 1000, 1000, State::Reading, 1000, charge });
            stalled.observe({ { 79 }, 2000, 2000, State::Reading, 2000 });
            const Tracker::Charge returned{ remaining - drop, charge.full };
            stalled.observe({ { 79 }, 3000, 3000, State::Reading, 3000, returned });
            require(qAbs(stalled.sessionUsage().used() - (800000 - remaining) / 10000.) < 1e-8,
                    "A missing reading alone must not trigger drift recovery");
            stalled.observe({ { 78 }, 4000, 4000, State::Reading, 4000, returned });
            require(qAbs(stalled.sessionUsage().used() - 2.) < 1e-8,
                    "Lost drift across a gauge gap");
            stalled.observe({ { 77 }, 5000, 5000, State::Reading, 5000, returned });
            require(qAbs(stalled.sessionUsage().used() - 3.) < 1e-8, "Replayed recovered drift");
        }
    }
    Tracker drifting;
    for (int i = 0; i <= 3; ++i) {
        const auto time = i * 1000;
        drifting.observe(
                { { 80 - i }, time, time, State::Reading, time, { 800000 - i * 1000, 1000000 } });
        drifting.observe({ { 80 - i },
                           time + 10,
                           time + 10,
                           State::Reading,
                           time + 10,
                           { 800000 - i * 1000, 1000000 } });
    }
    require(qAbs(drifting.sessionUsage().used() - 3.) < 1e-8, "Discarded drift on fallback");
    write("charge_full", "0");
    require(!gauge.sample().valid(), "Zero full charge");
}

void tracking()
{
    Tracker t;
    t.observe({ { 95 }, 0, 0, State::Other });
    t.observe({ { 94 }, 5000, 5000, State::Reading });
    t.observe({ { 93 }, 7000, 7000, State::Reading });
    t.observe({ { 92 }, 67010, 7010, State::Reading });
    t.observe({ { 92 }, 68000, 8000, State::Sleep });
    t.observe({ { 92 }, 69000, 9000, State::Sleep });
    t.observe({ { 90 }, 3689000, 9000, State::Sleep });
    t.observe({ { 89 }, 3690000, 10000, State::Other });
    t.observe({ { 88 }, 3700000, 12000, State::Other });
    const auto s = t.report().session;
    require(s.reading.milliseconds == 63000 && s.reading.points == 2, "Reading lost standby");
    require(s.other.milliseconds == 15000 && s.other.points == 2, "Lost time on Home");
    require(s.standby.milliseconds == 68000 && s.standby.points == 0, "Standby duration or loss");
    require(s.sleep.milliseconds == 3622000 && s.sleep.points == 3, "Double counted sleep");
    require(s.mixedPoints == 0 && s.duration() == 3700000, "Counted standby twice");
    const auto fields = t.diagnosticFields();
    require(fields.value("standby").toObject().value("ms").toInt() == 68000
                    && fields.value("percent").toInt() == 88
                    && fields.value("mixed_points").toInt() == 0,
            "Diagnostics differ from the displayed totals");
}

// Do not connect samples across a cable, missing reading, clock reset or USB export.
void boundaries()
{
    Tracker t;
    t.observe({ { 80 }, 0, 0, State::Other });
    t.observe({ { 78 }, 1000, 1000, State::Other });
    t.observe({ { 79 }, 2000, 2000, State::Other });
    t.observe({ { 78 }, 3000, 3000, State::Other });
    t.observe({ { 77, true }, 4000, 4000, State::Other });
    t.observe({ { 100, true, true }, 5000, 5000, State::Other });
    require(t.report().fullyCharged && t.report().current.other.points == 2,
            "Charge or gauge rebound");
    t.observe({ { 99 }, 6000, 6000, State::Other });
    require(t.report().unplugged && !t.report().current.other.points
                    && t.report().session.chargingMilliseconds == 2000,
            "Unplug did not start a fresh measurement");
    t.observe({ {}, 7000, 7000, State::Other });
    t.observe({ { 85 }, 8000, 8000, State::Other });
    t.observe({ { 82 }, -1, 9000, State::Other });
    t.observe({ { 81 }, 10000, 10000, State::Other });
    t.observe({ { 78 }, 1000, 1000, State::Other });
    t.observeUsb({ { 78 }, 1100, 1100, State::Other });
    t.observe({ { 68 }, 11000, 11000, State::Other });
    t.observe({ { 67 }, 12000, 12000, State::Other });
    const auto report = t.report();
    require(report.session.other.milliseconds == 5000 && report.session.other.points == 3
                    && report.current.other.points == 1,
            "Invalid battery interval");
}

void chargingBreaks()
{
    constexpr auto h = BatteryUsage::hour;
    constexpr int limit = 5 * 60000;
    Tracker tracker;
    const auto sample = [&](qint64 time, bool charging, int percent) {
        tracker.observe({ { percent, charging }, time, time, State::Home, time });
    };
    sample(0, true, 50);
    qint64 time = h;
    for (int gap : { limit - 1, limit, limit + 1 }) {
        sample(time, false, 60);
        sample(time + gap / 2, false, 59);
        sample(time + gap, true, 59);
        time += gap + h;
    }
    sample(time, false, 60);
    const auto report = tracker.report();
    const auto plot = report.lastDay({});
    require(plot.size() == 9 && plot[0].charging && plot[1].charging && plot[1].utc == h
                    && plot[1].percent == 60 && plot[2].utc == 2 * h + limit - 1,
            "Split a merged charge or smoothed away a change in charging speed");
    require(!plot[2].charging && !plot[3].charging && plot[4].charging,
            "Hid an exact five-minute break");
    require(!plot[5].charging && !plot[6].charging && plot[7].charging && !plot.last().charging,
            "Hid a break longer than five minutes");
    require(!report.timeline[1].charging && !report.timeline[4].charging
                    && report.session.chargingMilliseconds == 4 * h
                    && report.session.home.milliseconds == 3 * limit,
            "Chart grouping changed the observations or totals");

    using Interval = BatteryPoint::Interval;
    BatteryReport live;
    live.session.until = 25 * h;
    QVector<BatteryPoint> saved = { { h - 60000, 50, Interval::Unknown, true },
                                    { h + 60000, 52, Interval::Awake },
                                    { h + 120000, 52, Interval::Sleep, true },
                                    { h + 180000, 53, Interval::Awake } };
    live.timeline = { { h + 240000, 53, Interval::Unknown, true },
                      { 25 * h - 60000, 95, Interval::Awake },
                      { 25 * h, 95, Interval::Awake },
                      { 25 * h + 1, 95, Interval::Awake, true } };
    const auto day = live.lastDay(saved);
    require(day.size() == 7 && day.first().utc == h && day.first().percent == 51
                    && day.last().utc == 25 * h,
            "Grouped charging changed the chart bounds");
    require(day[1].charging && day[2].preceding == Interval::Sleep && !saved[1].charging,
            "Lost clipped charging, changed sleep or modified saved readings");
    require(!day[3].charging && !day[5].charging, "Bridged a restart or an unfinished break");

    // The visible tail of a long charge is short. The next connection really is short.
    live.timeline = {
        { h - 120000, 50, Interval::Unknown, true },   { h + 30000, 51, Interval::Awake },
        { h + 600000, 51, Interval::Awake, true },     { h + 659999, 51, Interval::Sleep },
        { 25 * h - 60000, 49, Interval::Awake, true }, { 25 * h, 50, Interval::Awake }
    };
    const auto clipped = live.lastDay({});
    require(clipped.size() == 6 && clipped[0].charging && !clipped[2].charging
                    && clipped[3].preceding == Interval::Sleep && clipped[4].charging,
            "Suppressed a clipped charge or applied the wrong one-minute cutoff");
}

void debuggingConnections()
{
    Tracker tracker;
    const auto sample = [&](qint64 time, bool charging) {
        tracker.observe({ { 80, charging }, time, time, State::Home, time });
    };
    sample(0, true);
    sample(30000, false);
    // No single connection lasts a minute, but together they form one visible period.
    for (int i = 0; i < 12; ++i) {
        sample(600000 + i * 30000, true);
        sample(610000 + i * 30000, false);
    }
    const auto report = tracker.report();
    const auto plot = report.lastDay({});
    require(plot.size() == 4 && !plot.first().charging && !plot[1].charging && plot[2].charging
                    && plot[2].utc == 600000 && plot.last().utc == 940000 && !plot.last().charging,
            "Expected one line across repeated short connections and no isolated charge");
    require(report.timeline.size() == 26 && report.timeline.first().charging
                    && !report.timeline[3].charging
                    && report.session.chargingMilliseconds == 150000,
            "Debugging connections changed the raw timeline or charging time");

    using Interval = BatteryPoint::Interval;
    BatteryReport rising;
    rising.session.until = 20 * BatteryUsage::hour;
    for (int i = 0; i < 18; ++i) {
        const auto plug = i * 8 * 60000;
        rising.timeline.append(BatteryPoint{ plug, 82 + i, Interval::Awake, true });
        rising.timeline.append(BatteryPoint{ plug + 5 * 60000, 83 + i, Interval::Awake });
    }
    const auto line = rising.lastDay({});
    require(line.size() == 2 && line.first().percent == 82 && line.last().percent == 100
                    && line.first().utc == 0 && line.last().utc == 141 * 60000,
            "Reconnect steps remained on a steady charging line");
    for (auto &point : rising.timeline)
        point.charging = true;
    require(rising.lastDay({}).size() == rising.timeline.size(),
            "Smoothed an uninterrupted charge");
}

void usbCharging()
{
    for (bool unplugBeforeRemount : { false, true }) {
        QTemporaryDir directory;
        require(directory.isValid(), "No USB charging profile");
        Tracker t;
        t.observe({ { 75 }, 0, 0, State::Reading, 0 });
        t.observe({ { 74 }, 1000, 1000, State::Reading, 1000 });
        t.observeUsb({ { 74, true }, 2000, 2000, State::Other, 2000 });
        t.observeUsb({ { 90, true }, 60000, 3000, State::Other, 60000 });
        t.observeUsb({ { 100, false, true }, 90000, 4000, State::Other, 90000 });
        if (unplugBeforeRemount)
            t.observeUsb({ { 100 }, 100000, 5000, State::Other, 100000 });
        t.observe({ { 99 }, 101000, 6000, State::Home, 101000 });
        t.observe({ { 98 }, 102000, 7000, State::Home, 102000 });
        const auto report = t.report();
        const int charged = unplugBeforeRemount ? 98000 : 99000;
        require(report.session.chargingMilliseconds == charged
                        && !report.session.standby.milliseconds && report.session.used() == 2
                        && report.current.home.points == 1 && report.current.used() == 1
                        && report.unplugged,
                "USB charging became drain or standby, or unplug kept the old charge cycle");
        require(report.timeline.size() >= 6 && report.timeline[2].charging
                        && report.timeline[4].charging && !report.timeline[5].charging,
                "USB charging missing from graph");
        History store(directory.path(), allow);
        BatteryUsage saved;
        require(store.finish(t.snapshot()) && reload(directory.path(), saved)
                        && saved.chargingMilliseconds == charged && saved.hours.size() == 1
                        && saved.hours.first().observed == 3000
                        && sql(directory.path(),
                               "SELECT count(*) FROM battery_samples WHERE charging=1")
                                == 3,
                "USB charge history was lost or counted towards the forecast");
    }
}

// The gauge may update only after resume. Opening Battery information cannot change attribution.
void delayedReading()
{
    Tracker t;
    t.observe({ { 82 }, 0, 0, State::Sleep });
    t.observe({ { 82 }, 3600000, 1000, State::Reading });
    t.observe({ { 80 }, 3601000, 2000, State::Reading });
    t.observe({ { 80 }, 3661000, 62000, State::Other });
    t.observe({ { 80 }, 3720000, 121000, State::Other });
    t.observe({ { 79 }, 3721000, 122000, State::Other });
    const auto usage = t.report().session;
    require(usage.sleep.points == 2 && usage.reading.points == 0 && usage.other.points == 0
                    && usage.mixedPoints == 1,
            "The last short interval took the whole drop");
}

void activities()
{
    Tracker t;
    t.observe({ { 90 }, 0, 0, State::Home });
    t.observe({ { 89 }, 1000, 1000, State::BuiltIn });
    t.observe({ { 87 }, 3000, 3000, State::Store });
    t.observe({ { 84 }, 6000, 6000, State::Other });
    t.observe({ { 80 }, 10000, 10000, State::Reading });
    t.observe({ { 75 }, 15000, 15000, State::Sleep });
    const auto usage = t.sessionUsage();
    require(usage.home.points == 1 && usage.builtIn.points == 2 && usage.store.points == 3
                    && usage.other.points == 4 && usage.reading.points == 5 && usage.used() == 15
                    && usage.duration() == 15000,
            "Nickel activities overlap Kobalt or each other");
}

void estimates(const QString &path)
{
    constexpr auto h = BatteryUsage::hour;
    constexpr auto day = 24 * h;
    Tracker t;
    const auto sample = [&](qint64 time, int level, bool charging = false) {
        t.observe({ { level, charging }, time, time, State::Home, time + h / 2 });
    };
    sample(0, 100);
    sample(h, 99);
    require(t.sessionUsage().estimate(1, 99).remaining < 0, "Extrapolated a single point");
    sample(day, 88);
    sample(2 * day, 88, true);
    sample(3 * day, 100);
    sample(4 * day, 76);
    const auto session = t.sessionUsage();
    const auto recent = session.estimate(1, 76);
    const auto week = session.estimate(7, 76);
    require(recent.observed == day && qAbs(recent.daily - 24) < .001 && recent.remaining == 76 * h,
            "Wrong partial hour or runtime");
    const auto fourDays = session.estimate(4, 76);
    require(week.observed == 3 * day && week.remaining < 0 && !week.daily,
            "The weekly estimate appeared before a week elapsed");
    require(qAbs(fourDays.daily - 12) < .001 && fourDays.remaining == 152 * h,
            "Charging changed the daily rate");
    require(t.report().timeline.at(3).charging && !t.report().timeline.at(4).charging,
            "Missing charge interval");
    History store(path, allow);
    require(store.finish(t.snapshot()), "Could not save hourly readings");
    BatteryUsage merged;
    require(reload(path, merged), "Could not reload hourly readings");
    merged.until = 14 * day;
    require(!merged.estimate(7, 76).observed && merged.estimate(30, 76).observed == 3 * day,
            "Old readings escaped their window after restart");
    sample(32 * day + 12 * h, 48);
    require(t.sessionUsage().estimate(30, 48).remaining > 0,
            "Charging at the start of the month hid an otherwise complete estimate");
    sample(40 * day, 40);
    const auto longSleep = t.sessionUsage();
    require(longSleep.hours.size() == BatteryUsage::retainedHours && store.finish(t.snapshot())
                    && reload(path, merged) && merged.hours.size() == BatteryUsage::retainedHours,
            "History is not bounded");
    Tracker clock;
    clock.observe({ { 99 }, 0, 0, State::Reading, 0 });
    clock.observe({ { 95 }, h, h, State::Reading, day });
    require(clock.sessionUsage().hours.isEmpty(), "Clock correction counted as usage");
}

void forecastBoundaries()
{
    constexpr auto h = BatteryUsage::hour;
    constexpr qint64 minute = 60000;
    Tracker early, live;
    early.observe({ { 80 }, 0, 0, State::Reading, 0 });
    early.observe({ { 78 }, h / 2, h / 2, State::Reading, h / 2 });
    live.observe({ { 78 }, h / 2, h / 2, State::Home, h / 2 });
    const auto now = 48 * h + h / 2;
    live.observe({ { 74 }, now, now, State::Home, now });
    auto joined = early.sessionUsage();
    joined.add(live.sessionUsage());
    const auto estimate = joined.estimate(2, 74);
    require(estimate.observed == 48 * h && estimate.remaining >= 0,
            "Restart counted both halves of a boundary hour");
    QTemporaryDir directory;
    require(directory.isValid(), "No shared hour profile");
    BatteryUsage stored;
    require(History(directory.path(), allow).finish(early.snapshot())
                    && History(directory.path(), allow).finish(live.snapshot())
                    && reload(directory.path(), stored),
            "Could not reload shared hour");
    stored.until = now;
    require(stored.estimate(2, 74).remaining == estimate.remaining,
            "Archiving a shared hour changed the estimate");

    Tracker month;
    const auto event = [&](qint64 time, int level, bool powered) {
        month.observe({ { level, powered }, time, time, State::Home, time });
    };
    event(0, 100, false);
    event(h + 10 * minute, 100, true);
    event(h + 50 * minute, 100, false);
    event(721 * h + h / 2, 80, false);
    const auto usage = month.sessionUsage();
    require(usage.estimate(30, 80).remaining > 0, "Charging hid evidence of a complete month");
    QTemporaryDir archive;
    require(archive.isValid() && History(archive.path(), allow).finish(month.snapshot())
                    && reload(archive.path(), stored),
            "Could not reload month");
    stored.until = usage.until;
    require(stored.estimate(30, 80).remaining == usage.estimate(30, 80).remaining,
            "Restart hid the monthly forecast");

    for (int drift : { 0, 1 }) {
        Tracker wake;
        wake.observe({ { 80 }, 0, 0, State::Sleep, 0 });
        wake.observe({ { 80 }, 48 * h, 1000, State::Sleep, 48 * h });
        wake.observe({ { 75 }, 48 * h + drift, 1000 + drift, State::Reading, 48 * h });
        const auto result = wake.sessionUsage();
        const auto forecast = result.estimate(2, 75);
        require(result.sleep.points == 5 && forecast.observed == 48 * h
                        && qFuzzyCompare(forecast.daily, 2.5),
                "Same-millisecond wake lost a drop");
    }

    // The opposite rounding can put a delayed gauge update just inside a
    // new UTC hour even though the boot clock has not ticked.
    Tracker boundary;
    boundary.observe({ { 80 }, 0, 0, State::Home, 0 });
    boundary.observe({ { 79 }, 46 * h, 46 * h, State::Sleep, 46 * h });
    boundary.observe({ { 79 }, 47 * h, 46 * h, State::Home, 47 * h });
    boundary.observe({ { 79 }, 47 * h, 46 * h, State::Home, 47 * h + 1 });
    boundary.observe({ { 78 }, 47 * h, 46 * h, State::Home, 47 * h + 1 });
    boundary.observe({ { 78 }, 48 * h, 47 * h, State::Home, 48 * h });
    require(qFuzzyCompare(boundary.sessionUsage().estimate(2, 78).daily, 1.0),
            "UTC rounding at the hour boundary hid a two-point forecast");
    QTemporaryDir rounding;
    require(rounding.isValid() && History(rounding.path(), allow).finish(boundary.snapshot())
                    && reload(rounding.path(), stored),
            "Could not reload boundary drop");
    stored.until = 48 * h;
    require(qFuzzyCompare(stored.estimate(2, 78).daily, 1.0),
            "Restart lost a drop at the hour boundary");
}

void clockJumpCollision()
{
    constexpr auto h = BatteryUsage::hour;
    constexpr qint64 minute = 60000;
    for (bool checkpoint : { false, true }) {
        QTemporaryDir directory;
        require(directory.isValid(), "No clock jump profile");
        History store(directory.path(), allow);
        Tracker t;
        const auto event = [&](int time, int level, int offset = 0) {
            const auto boot = time * minute;
            t.observe({ { level }, boot, boot, State::Home, boot + offset * h });
        };
        event(0, 80);
        event(15, 79);
        if (checkpoint)
            require(store.finish(store.capture(t)), "Cannot save first hour");
        event(16, 79, Tracker::historyHours);
        event(17, 79, Tracker::historyHours);
        event(18, 79);
        event(20, 79);
        const auto intact = [&](const BatteryUsage &use) {
            return use.hours.size() == 1 && use.hours.first().start == 0
                    && use.hours.first().observed == 17 * minute && use.hours.first().points == 1;
        };
        BatteryUsage saved;
        require(intact(t.sessionUsage()) && store.finish(store.capture(t))
                        && reload(directory.path(), saved) && intact(saved),
                "A future hour overwrote an earlier reading");
    }

    // A lasting one-hour correction must not block new data at each wrap.
    Tracker full;
    const auto age = (Tracker::historyHours - 1) * h;
    full.observe({ { 80 }, 0, 0, State::Home, 0 });
    full.observe({ { 75 }, age, age, State::Home, age });
    for (int i = 0; i <= 8; ++i) {
        const auto boot = age + i * h / 4;
        full.observe({ { 75 }, boot, boot, State::Home, boot + h });
    }
    const auto hours = full.sessionUsage().hours;
    require(hours.size() >= 2 && hours[0].start == age + 2 * h && hours[0].observed == h
                    && hours[1].start == age + h && hours[1].observed == h,
            "A full buffer rejected new time after a one-hour correction");
}

void correctedForecast()
{
    constexpr auto h = BatteryUsage::hour;
    constexpr auto minute = h / 60;
    Tracker t;
    t.observe({ { 80 }, 0, 0, State::Reading, 0 });
    const auto end = 48 * h + 50 * minute;
    t.observe({ { 75 }, end, end, State::Reading, end });
    t.observe({ { 75 }, end + minute, end + minute, State::Home, 48 * h + 10 * minute });
    const auto use = t.sessionUsage();
    const auto forecast = use.estimate(2, 75);
    require(forecast.observed == 48 * h && forecast.reading == 48 * h
                    && qFuzzyCompare(forecast.daily, 5. * 24 * h / end),
            "Clock rollback included future minutes in the forecast");
    QTemporaryDir dir;
    BatteryUsage stored;
    require(dir.isValid() && History(dir.path(), allow).finish(t.snapshot())
                    && reload(dir.path(), stored),
            "Could not reload corrected forecast");
    stored.until = use.until;
    require(stored.estimate(2, 75).remaining == forecast.remaining,
            "Restart changed a corrected forecast");

    // Future hours must not crowd a complete month out of the archive query.
    const auto now = QDateTime::currentMSecsSinceEpoch() / h * h;
    constexpr auto month = 30 * 24 * h;
    Tracker future;
    future.observe({ { 90 }, 0, 0, State::Home, now - month });
    future.observe({ { 70 }, month, month, State::Home, now });
    future.observe({ { 70 }, month + h, month + h, State::Home, now + 24 * h });
    future.observe({ { 69 }, month + 7 * h, month + 7 * h, State::Home, now + 30 * h });
    QTemporaryDir archive;
    require(archive.isValid() && History(archive.path(), allow).finish(future.snapshot())
                    && reload(archive.path(), stored),
            "Could not load archive after clock jump");
    require(stored.until >= now && stored.until < now + 24 * h, "Missing archive cutoff");
    stored.until = now;
    require(stored.estimate(30, 70).remaining > 0 && stored.estimate(30, 70).observed == month,
            "Future hours displaced a complete month after restart");
}

void clockCorrections()
{
    constexpr auto h = BatteryUsage::hour;
    constexpr auto day = 24 * h;
    QTemporaryDir dir;
    require(dir.isValid(), "No clock profile");
    const auto path = dir.path();
    Tracker tracker;
    History store(path, allow);
    tracker.observe({ { 85 }, 0, 0, State::Home, 0 });
    tracker.observe({ { 83 }, h, h, State::Home, h });
    require(store.finish(store.capture(tracker)), "No initial clock checkpoint");
    tracker.observe({ { 83 }, 2 * h, 2 * h, State::Home, 100 * day });
    require(store.finish(store.capture(tracker)), "Failed clock jump checkpoint");
    tracker.observe({ { 83 }, 3 * h, 3 * h, State::Home, 3 * h });
    require(store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_hourly") == 1
                    && sql(path, "SELECT count(*) FROM battery_samples") == 4
                    && sql(path, "SELECT count(*) FROM battery_samples WHERE gap=1") == 3,
            "Clock jump lost valid history or joined discontinuous readings");
    tracker.observe({ { 83, true }, 4 * h, 4 * h, State::Home, 4 * h });
    tracker.observe({ { 83, true }, 5 * h, 5 * h, State::Home, 2 * h });
    require(store.finish(store.capture(tracker)), "Failed backward checkpoint");
    tracker.observe({ { 83, true }, 8 * h, 8 * h, State::Home, 5 * h });
    require(store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_hourly") == 2,
            "Backward clock acknowledged an unsaved hour");

    Tracker adjusted;
    adjusted.observe({ { 80 }, 0, 0, State::Home, 0 });
    adjusted.observe({ { 79 }, h, h, State::Home, h });
    adjusted.observe({ { 79 }, 2 * h, 2 * h, State::Home, h });
    adjusted.observe({ { 78 }, 2 * h, 2 * h, State::Home, h });
    auto usage = adjusted.sessionUsage();
    require(usage.home.points == 2 && usage.hours.size() == 1 && usage.hours.first().points == 1,
            "Clock correction moved a delayed drop into an earlier hour");
    adjusted.observe({ { 77 }, 3 * h, 3 * h, State::Home, 2 * h });
    usage = adjusted.sessionUsage();
    require(usage.hours.size() == 2 && usage.hours.first().points == 1,
            "Clock correction suppressed the next reliable drop");
}

void readingForecast(const QString &path)
{
    constexpr auto h = BatteryUsage::hour;
    Tracker t;
    const auto sample = [&](int time, int awake, int percent, State state) {
        t.observe({ { percent }, time * h, awake * h, state, time * h });
    };
    sample(0, 0, 100, State::Reading);
    sample(4, 2, 96, State::Kobalt);
    sample(9, 7, 94, State::BuiltIn);
    sample(15, 13, 84, State::Sleep);
    sample(45, 13, 78, State::Home);
    sample(48, 16, 76, State::Other);
    const auto session = t.sessionUsage();
    const auto estimate = session.estimate(2, 76);
    require(estimate.observed == 48 * h && estimate.reading == 10 * h
                    && qFuzzyCompare(estimate.daily, 12.) && estimate.remaining == 152 * h
                    && estimate.readingLeft == 152 * h * 10 / 48,
            "Expected two readers and page standby, excluding menus and sleep");
    require(session.standby.milliseconds == 2 * h && session.reading.milliseconds == 9 * h,
            "Reading forecast changed activity totals");
    BatteryUsage stored;
    require(History(path, allow).finish(t.snapshot()) && reload(path, stored),
            "Cannot reload the forecast");
    stored.until = session.until;
    require(stored.estimate(2, 76).readingLeft == estimate.readingLeft,
            "Lost reading hours on restart");
    BatteryUsage old;
    old.until = 49 * h;
    old.hours.append(BatteryUsage::Hour{ 48 * h, h, 2 });
    require(old.estimate(2, 76).remaining < 0, "One hour produced a two-day forecast");
    auto legacy = stored;
    for (auto &bin : legacy.hours)
        bin.reading = -1;
    require(legacy.estimate(2, 76).readingLeft < 0 && legacy.estimate(2, 76).remaining == 152 * h,
            "Old hours fabricated reading time or hid a valid runtime");
    auto sparse = stored;
    sparse.hours.resize(12);
    require(sparse.estimate(2, 76).remaining < 0, "A long gap produced a forecast");
    auto early = stored;
    early.hours.first().observed = h / 2;
    early.hours.first().reading = h / 2;
    require(early.estimate(2, 76).remaining < 0, "Rounded the first partial hour down");
    auto flat = stored;
    for (auto &bin : flat.hours)
        bin.points = 1. / 48;
    require(flat.estimate(2, 76).remaining < 0, "One point produced a forecast");
    stored.add(old);
    require(stored.estimate(2, 76).reading == 9 * h && stored.estimate(2, 76).tracked == 47 * h
                    && stored.estimate(7, 76).reading == 10 * h,
            "Reading share used missing or expired history");
}

// Keep sleep endpoints separate from gaps in the data.
void timeline()
{
    using Interval = BatteryPoint::Interval;
    Tracker t;
    t.observe({ { 91 }, 0, 0, State::Other, 0 });
    for (int i = 1; i < 500; ++i)
        t.observe({ { 91 }, i, i, State::Reading, i });
    const auto flat = t.report().timeline;
    require(flat.size() == 2 && flat.first().utc == 0 && flat.last().utc == 499,
            "Repeated notifications displaced a flat line");
    t.observe({ { 91 }, 500, 500, State::Sleep, 500 });
    t.observe({ { 90 }, 1600, 600, State::Sleep, 1600 });
    t.observe({ { 89 }, 3600, 600, State::Reading, 3600 });
    t.observe({ { 88 }, 4000, 1000, State::Reading, 4000 });
    t.observe({ {}, 4100, 1100, State::Other, 4100 });
    t.observe({ { 87 }, 4200, 1200, State::Other, 4200 });
    t.observeUsb({ { 87 }, 4300, 1300, State::Other, 4300 });
    t.observe({ { 98 }, 5000, 2000, State::Other, 5000 });
    const auto plot = t.report().timeline;
    require(plot.size() == 6 && plot[1].utc == 500 && plot[2].utc == 3600
                    && plot[2].preceding == Interval::Sleep && plot[2].percent == 89
                    && plot[3].preceding == Interval::Awake
                    && plot[4].preceding == Interval::Unknown
                    && plot[5].preceding == Interval::Unknown,
            "Sleep, missing samples or USB crossed a graph segment");
    for (int i = 1; i <= 500; ++i)
        t.observe({ { 80 + i % 2 }, 5000 + i, 2000 + i, State::Other, 5000 + i });
    const auto ring = t.report().timeline;
    require(ring.size() == 256 && ring.first().utc == 5245 && ring.last().utc == 5500,
            "Recent levels were lost or reordered on wrap");
    const auto joined = t.report().lastDay({ { 500, 94, Interval::Unknown } });
    require(joined.size() == 257 && joined[1].preceding == Interval::Unknown,
            "Wrapped ring connected across an unknown interval");
    t.observe({ { 77 }, 1, 1, State::Other, 1 });
    require(t.report().timeline.size() == 1, "Timeline crossed a clock reset");
}

void timelineContinuity()
{
    using Interval = BatteryPoint::Interval;
    constexpr auto h = BatteryUsage::hour;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QTemporaryDir directory;
    require(directory.isValid(), "No profile");
    Tracker tracker;
    tracker.observe({ { 80 }, 0, 0, State::Reading, now - 3 * h });
    tracker.observe({ { 80 }, 3 * h, 3 * h, State::Reading, now, {}, true });
    BatteryUsage previous;
    require(History(directory.path(), allow).finish(tracker.snapshot())
                    && reload(directory.path(), previous) && previous.samples.size() == 2
                    && previous.samples.last().utc == now
                    && previous.samples.last().preceding == Interval::Awake,
            "Shutdown lost the last flat interval");

    BatteryReport adjusted;
    adjusted.session.until = now + 4 * h;
    adjusted.timeline = { { now + h, 79, Interval::Unknown },
                          { now + 3 * h, 78, Interval::Awake },
                          { now + 2 * h, 77, Interval::Unknown },
                          { now + 4 * h, 76, Interval::Awake } };
    const auto plot = adjusted.lastDay(previous.samples);
    require(plot.size() == 5 && plot[2].percent == 79 && plot[3].preceding == Interval::Unknown
                    && plot[3].percent == 77,
            "Clock correction lost earlier sessions or joined across the gap");

    QTemporaryDir corrected;
    Tracker history;
    history.observe({ { 80 }, 0, 0, State::Reading, now - 3 * h });
    history.observe({ { 79 }, 2 * h, 2 * h, State::Reading, now - h });
    history.observe({ { 78 }, 3 * h, 3 * h, State::Sleep, now - 2 * h });
    history.observe({ { 77 }, 5 * h, 3 * h, State::Reading, now });
    require(corrected.isValid() && History(corrected.path(), allow).finish(history.snapshot())
                    && reload(corrected.path(), previous) && previous.samples.size() == 3
                    && previous.samples[1].percent == 78
                    && previous.samples[1].preceding == Interval::Unknown
                    && previous.samples.last().preceding == Interval::Sleep,
            "Restart restored a superseded reading after a clock correction");

    QTemporaryDir boundary;
    Tracker crossing;
    crossing.observe({ { 80 }, 0, 0, State::Reading, now - 24 * h - h / 2 });
    crossing.observe({ { 79 }, h, h, State::Reading, now - 23 * h - h / 2 });
    crossing.observe({ { 78 }, 2 * h, 2 * h, State::Sleep, now - 25 * h });
    crossing.observe({ { 77 }, 4 * h, 2 * h, State::Reading, now - 23 * h });
    require(boundary.isValid() && History(boundary.path(), allow).finish(crossing.snapshot())
                    && reload(boundary.path(), previous) && previous.samples.size() == 2
                    && previous.samples.first().percent == 78
                    && previous.samples.last().preceding == Interval::Sleep,
            "Clock correction lost the sleep crossing the 24-hour boundary");

    Tracker wrapped;
    wrapped.observe({ { 80 }, 0, 0, State::Reading, now - 1000 });
    const auto saved = wrapped.revision();
    for (int i = 1; i <= 256; ++i)
        wrapped.observe({ { 80 + i % 2 }, i, i, State::Reading, now - 1000 + i });
    require(wrapped.snapshot(saved).samples.first().preceding == Interval::Awake,
            "Checkpoint lost a saved predecessor");
    wrapped.observe({ { 81 }, 257, 257, State::Reading, now - 743 });
    const auto pending = wrapped.snapshot(saved);
    require(pending.samples.size() == 256 && pending.samples.first().preceding == Interval::Unknown
                    && pending.samples.last().preceding == Interval::Awake,
            "Checkpoint connected across an evicted unsaved observation");
}

void archivedTimeline()
{
    using Interval = BatteryPoint::Interval;
    constexpr auto h = BatteryUsage::hour;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QTemporaryDir directory;
    require(directory.isValid(), "No profile");
    const auto path = directory.path();
    sql(path, "PRAGMA application_id=1262633300");
    sql(path, "PRAGMA user_version=2");
    sql(path,
        "CREATE TABLE battery_totals(session TEXT,activity TEXT,elapsed_ms INTEGER,"
        "points INTEGER,PRIMARY KEY(session,activity))");
    sql(path,
        "CREATE TABLE battery_hourly(session TEXT,start_ms INTEGER,observed_ms INTEGER,"
        "points REAL,reading_ms INTEGER,PRIMARY KEY(session,start_ms))");
    sql(path,
        "CREATE TABLE battery_samples(session TEXT,sequence INTEGER,utc_ms INTEGER,"
        "percent INTEGER,activity TEXT,charging INTEGER,PRIMARY KEY(session,sequence))");
    for (const auto *key :
         { "kobalt", "home", "built_in_reader", "store", "other", "sleep", "mixed", "charging" })
        sql(path, QStringLiteral("INSERT INTO battery_totals VALUES('old','%1',0,0)").arg(key));
    sql(path, "INSERT INTO battery_totals VALUES('old','standby',60000,1)");
    sql(path,
        QStringLiteral("INSERT INTO battery_samples VALUES('old',1,%1,95,'sleep',0),"
                       "('old',2,%2,93,'home',1),('old',3,%3,99,'home',0),"
                       "('future',1,%4,77,'other',0)")
                .arg(now - 25 * h)
                .arg(now - 23 * h)
                .arg(now - 20 * h)
                .arg(now + h));
    BatteryUsage prior;
    require(reload(path, prior) && sql(path, "PRAGMA user_version") == 2
                    && prior.duration() == 60000 && prior.samples.size() == 3
                    && prior.samples[1].charging,
            "Cannot view v2 without upgrading");
    Tracker live;
    live.observe({ { 80 }, 0, 0, State::Reading, now - h, { 800000, 1000000 } });
    live.observe({ { 80 }, h / 2, h / 4, State::Reading, now - h / 2, { 795000, 1000000 } });
    live.observeUsb({ { 80 }, h / 2, h / 4, State::Reading, now - h / 2 });
    live.observe({ { 81 }, h, h / 2, State::Home, now });
    const auto plot = live.report().lastDay(prior.samples);
    require(plot.size() == 5 && plot[0].utc == now - 24 * h && plot[0].percent == 94
                    && plot[1].preceding == Interval::Sleep && plot[2].preceding == Interval::Awake
                    && plot[3].preceding == Interval::Unknown
                    && plot[4].preceding == Interval::Unknown,
            "Bad window edge, reboot or USB gap");
    sql(path,
        "CREATE TRIGGER interrupt_upgrade BEFORE INSERT ON battery_samples "
        "BEGIN SELECT RAISE(ABORT,'interrupted'); END");
    require(!History(path, allow).finish(live.snapshot()) && sql(path, "PRAGMA user_version") == 2
                    && reload(path, prior) && prior.used() == 1,
            "Failed save changed v2 data");
    sql(path, "DROP TRIGGER interrupt_upgrade");
    History store(path, allow);
    require(store.finish(live.snapshot()) && sql(path, "PRAGMA user_version") == 3
                    && store.previous(prior) && prior.used() == 1
                    && live.report().lastDay(prior.samples).size() == plot.size(),
            "Replayed a checkpoint");
    require(reload(path, prior) && prior.duration() == 60000 + h / 2 && prior.used() == 1.5
                    && prior.standby.milliseconds == 60000 + h / 4 && prior.separateStandby == 60000
                    && prior.samples.size() == 5
                    && prior.samples.last().preceding == Interval::Unknown,
            "Upgrade changed totals or connected USB readings");
    BatteryReport next;
    next.session.until = now + 4 * h;
    require(next.lastDay(prior.samples).size() == 3, "Did not roll the 24-hour window forward");
    next.session.until = now + 25 * h;
    require(next.lastDay(prior.samples).isEmpty(), "Showed stale readings");
}

void history(const QString &path)
{
    BatteryUsage previous;
    Tracker t;
    constexpr auto h = BatteryUsage::hour;
    t.observe({ { 80 }, 0, 0, State::Home, 0 });
    t.observe({ { 77 }, h, h, State::BuiltIn, h });
    const auto file = path + "/battery.sqlite";
    require(reload(path, previous) && !QFile::exists(file), "Empty read created a database");
    History store(path, allow);
    require(store.finish({}) && !QFile::exists(file), "Empty save created a database");
    require(store.finish(t.snapshot()) && store.finish(t.snapshot()), "Cannot checkpoint twice");
    require(store.previous(previous) && !previous.used() && previous.hours.isEmpty(),
            "Battery information double counted the live session");
    require(reload(path, previous) && previous.used() == 3 && previous.hours.size() == 1
                    && sql(path, "SELECT count(*) FROM battery_samples") == 2,
            "Duplicate checkpoint");
    require(!QFile::exists(path + "/kobalt.sqlite") && !QFile::exists(path + "/battery-usage.json"),
            "Touched another store");
    t.observe({ { 75 }, h * 2, h * 2, State::Other, h * 2 });
    sql(path,
        "CREATE TRIGGER fail_sample BEFORE INSERT ON battery_samples BEGIN SELECT RAISE(ABORT,'interrupted'); END");
    require(!store.finish(t.snapshot()) && reload(path, previous) && previous.used() == 3
                    && previous.hours.size() == 1,
            "Failed sample partially advanced the totals");
    sql(path, "DROP TRIGGER fail_sample");
    require(store.finish(t.snapshot()) && reload(path, previous) && previous.used() == 5
                    && previous.builtIn.points == 2 && previous.hours.size() == 2,
            "Retry lost observations");
    History next(path, allow);
    require(next.finish(t.snapshot()) && next.previous(previous) && previous.used() == 5
                    && reload(path, previous) && previous.used() == 10
                    && previous.hours.size() == 2,
            "Restart lost session or split a shared hour");
    require(sql(path, "SELECT count(*) FROM battery_totals") == 18, "Unbounded session totals");
    t.observe({ { 70 }, 100 * 24 * h, 100 * 24 * h, State::Home, 100 * 24 * h });
    require(next.finish(t.snapshot()), "Cannot prune old rows");
    require(sql(path, "SELECT min(utc_ms) FROM battery_samples") >= 70 * 24 * h
                    && sql(path, "SELECT min(start_ms) FROM battery_hourly") >= 10 * 24 * h
                    && sql(path, "SELECT count(*) FROM battery_hourly") == 90 * 24
                    && reload(path, previous) && previous.used() == 15,
            "Retention changed lifetime totals");
    sql(path, "PRAGMA user_version=99");
    require(!next.finish(t.snapshot()) && !reload(path, previous)
                    && sql(path, "PRAGMA user_version") == 99,
            "Changed unsupported history");
    sql(path, "PRAGMA user_version=2");
    sql(path, "PRAGMA application_id=123");
    require(!next.finish(t.snapshot()) && !reload(path, previous)
                    && sql(path, "PRAGMA application_id") == 123,
            "Touched a foreign database");
}

void migration()
{
    QTemporaryDir directory;
    require(directory.isValid(), "No migration profile");
    const auto path = directory.path();
    const auto file = path + "/battery-usage.json";
    Tracker tracker;
    tracker.observe({ { 99 }, 0, 0, State::Reading, 0 });
    tracker.observe({ { 95 }, 3600000, 3600000, State::Other, 3600000 });
    auto data = tracker.diagnosticFields();
    data["schema"] = 1;
    data["extra"] = true;
    data["hours"] = QJsonArray{ QJsonArray{ 0, 3600000, 4 } };
    BatteryUsage previous;
    History store(path, allow);
    for (const auto *key : { "schema", "sleep", "charging_ms", "mixed_points", "hours", "store" }) {
        auto broken = data;
        broken[key] = -1;
        require(storage::writeJson(file, broken) && !reload(path, previous)
                        && !store.finish(tracker.snapshot()) && storage::readJson(file) == broken
                        && !QFile::exists(path + "/battery.sqlite"),
                "Replaced damaged legacy history");
    }
    auto oversized = data;
    oversized["extra"] = QString(65536, QLatin1Char('a'));
    require(storage::writeJson(file, oversized) && !store.finish(tracker.snapshot())
                    && !QFile::exists(path + "/battery.sqlite"),
            "Migrated oversized history");
    require(storage::writeJson(file, data) && reload(path, previous) && previous.used() == 4
                    && store.finish(tracker.snapshot()) && store.finish(tracker.snapshot())
                    && reload(path, previous) && previous.used() == 8 && previous.hours.size() == 1
                    && previous.hours.first().reading < 0 && storage::readJson(file) == data,
            "Migration lost data or imported twice");
}

// A quiet gauge still saves the whole session, including several short sleeps.
void saveIntervals()
{
    constexpr qint64 minute = 60000;
    for (const int end : { 14, 15, 60 }) {
        QTemporaryDir dir;
        require(dir.isValid(), "No checkpoint profile");
        Tracker tracker;
        {
            History store(dir.path(), allow);
            const auto event = [&](int time, State state) {
                tracker.observe({ { 80 }, time * minute, time * minute, state, time * minute });
                store.consider(tracker);
            };
            event(0, State::Reading);
            event(3, State::Sleep);
            event(8, State::Reading);
            event(12, State::Sleep);
            event(end, State::Home);
        }
        BatteryUsage saved;
        require(reload(dir.path(), saved), "Missing checkpoint");
        if (end < 15)
            require(!QFile::exists(dir.path() + "/battery.sqlite"), "Saved too soon");
        else
            require(saved.reading.milliseconds == 7 * minute
                            && saved.sleep.milliseconds == (end - 7) * minute && !saved.used()
                            && sql(dir.path(), "SELECT count(*) FROM battery_samples") == 5,
                    "Unchanged percentage lost short sessions");
    }
}

// Plugging in is an early opportunity, but cable chatter must not force a write.
void chargingInterval()
{
    for (const int minutes : { 4, 5 }) {
        QTemporaryDir dir;
        require(dir.isValid(), "No charging profile");
        Tracker tracker;
        const auto elapsed = minutes * 60000;
        {
            History store(dir.path(), allow);
            tracker.observe({ { 65 }, 0, 0, State::Reading, 0 });
            store.consider(tracker);
            tracker.observe({ { 65, true }, elapsed, elapsed, State::Home, elapsed });
            store.consider(tracker);
        }
        require(QFile::exists(dir.path() + "/battery.sqlite") == (minutes == 5),
                "Wrong charging checkpoint interval");
    }
}

void reconnect()
{
    QTemporaryDir dir;
    require(dir.isValid(), "No replug profile");
    Tracker tracker;
    {
        History store(dir.path(), allow);
        const auto event = [&](int minute, bool plugged) {
            const auto time = minute * 60000;
            tracker.observe({ { 65, plugged }, time, time, State::Home, time });
            store.consider(tracker);
        };
        event(0, true);
        event(1, false);
        event(6, true);
    }
    BatteryUsage usage;
    require(reload(dir.path(), usage) && usage.home.milliseconds == 5 * 60000,
            "Missed a charging opportunity after booting on external power");
}

// An unavailable card leaves the observations pending until another eligible event.
void retryBatch()
{
    constexpr qint64 minute = 60000;
    QTemporaryDir dir;
    require(dir.isValid(), "No retry profile");
    QSemaphore refused;
    Tracker tracker;
    int attempts = 0;
    {
        History store(dir.path(), [&](const History::Operation &op) {
            if (++attempts == 1) {
                refused.release();
                return false;
            }
            return op();
        });
        const auto event = [&](int time, int level) {
            tracker.observe(
                    { { level }, time * minute, time * minute, State::Home, time * minute });
            store.consider(tracker);
        };
        event(0, 80);
        event(15, 79);
        require(refused.tryAcquire(1, 5000), "No initial attempt");
        // An empty final snapshot takes the writer lock without changing the saved data.
        require(store.finish({}), "Failed to drain refused attempt");
        event(19, 78);
        require(store.finish({}) && attempts == 1, "Retry before cooldown");
        event(20, 77);
    }
    BatteryUsage result;
    require(attempts == 2 && reload(dir.path(), result) && result.used() == 3
                    && result.duration() == 20 * minute
                    && sql(dir.path(), "SELECT count(*) FROM battery_samples") == 4,
            "Retry skipped or duplicated an observation");
}

// A commit acknowledges only the captured changes. Later drops can revise earlier hours.
void incrementalHistory()
{
    QTemporaryDir dir;
    require(dir.isValid(), "No incremental profile");
    const auto path = dir.path();
    History store(path, allow);
    Tracker tracker;
    constexpr auto h = BatteryUsage::hour;
    tracker.observe({ { 80 }, 0, 0, State::Reading, 0 });
    tracker.observe({ { 80 }, h, h, State::Reading, h });
    const auto first = store.capture(tracker);
    tracker.observe({ { 80 }, h * 2, h * 2, State::Reading, h * 2 });
    require(store.finish(first), "Initial save failed");
    require(sql(path, "PRAGMA page_size") == 512, "Unexpected new battery database page size");
    const auto next = store.capture(tracker);
    require(next.samples.isEmpty() && next.usage.hours.size() == 1
                    && next.usage.hours.first().start == h,
            "Snapshot included unchanged data or lost a later hour");
    sql(path,
        "CREATE TRIGGER fixed_home BEFORE UPDATE ON battery_totals WHEN OLD.activity='home' BEGIN SELECT RAISE(ABORT,'unchanged'); END");
    require(store.finish(next), "Rewrote unchanged totals");
    tracker.observe({ { 77 }, h * 3, h * 3, State::Reading, h * 3 });
    auto drop = store.capture(tracker);
    require(drop.samples.size() == 1 && drop.usage.hours.size() == 3, "Missing late drop");
    sql(path,
        "CREATE TRIGGER fail_delta BEFORE INSERT ON battery_samples BEGIN SELECT RAISE(ABORT,'busy'); END");
    require(!store.finish(drop), "Accepted failed delta");
    const auto timings = store.writeDiagnostics();
    require(timings.value("attempts").toInt() == 3 && timings.value("failed").toInt() == 1
                    && timings.value("total_us").toDouble() >= timings.value("max_us").toDouble()
                    && timings.value("max_us").toDouble() >= timings.value("last_us").toDouble()
                    && timings.value("last_us").toDouble() > 0,
            "Missing failed or successful write timing");
    sql(path, "DROP TRIGGER fail_delta");
    tracker.observe({ { 76 }, h * 4, h * 4, State::Reading, h * 4 });
    drop = store.capture(tracker);
    require(drop.samples.size() == 2 && drop.usage.hours.size() == 4 && store.finish(drop)
                    && sql(path, "SELECT count(*) FROM battery_hourly WHERE points=1") == 4
                    && sql(path, "SELECT count(*) FROM battery_samples") == 3,
            "Retry failed to correct earlier hours");
    const auto clean = store.capture(tracker);
    require(clean.samples.isEmpty() && clean.usage.hours.isEmpty(), "Repeated clean data");
    store.storageReleased();
    require(QFile::remove(path + "/battery.sqlite") && store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_hourly") == 4
                    && sql(path, "SELECT count(*) FROM battery_samples") == 3,
            "USB replacement lost the live history");
    tracker.observe({ { 75 }, h * 5, h * 5, State::Home, h * 5 });
    require(QFile::remove(path + "/battery.sqlite") && !store.finish(store.capture(tracker))
                    && !QFile::exists(path + "/battery.sqlite")
                    && store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_samples") == 4,
            "Recreated a partial database from an incremental snapshot");
}

void remount()
{
    QTemporaryDir dir;
    require(dir.isValid(), "No USB reconciliation profile");
    const auto path = dir.path();
    const auto file = path + "/battery.sqlite";
    constexpr auto h = BatteryUsage::hour;
    Tracker tracker;
    History store(path, allow);
    tracker.observe({ { 80 }, 0, 0, State::Reading, 0 });
    tracker.observe({ { 79 }, h, h, State::Reading, h });
    require(store.finish(store.capture(tracker)) && QFile::copy(file, file + ".old"),
            "No first USB checkpoint");
    tracker.observe({ { 78 }, 2 * h, 2 * h, State::Home, 2 * h });
    require(store.finish(store.capture(tracker)), "No second USB checkpoint");
    for (const auto *table : { "battery_hourly", "battery_samples", "battery_totals" })
        sql(path,
            QString("CREATE TRIGGER unchanged_%1 BEFORE INSERT ON %1 BEGIN SELECT RAISE(ABORT,'unchanged'); END")
                    .arg(table));
    store.storageReleased();
    require(store.finish(store.capture(tracker)), "Remount rewrote unchanged rows");
    store.storageReleased();
    require(QFile::remove(file) && QFile::rename(file + ".old", file)
                    && store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_hourly") == 2
                    && sql(path, "SELECT count(*) FROM battery_samples") == 3
                    && sql(path, "SELECT SUM(points) FROM battery_totals") == 2,
            "Older same-session copy was not repaired");

    // Reproduce a full 90-day history. Add a partial hour on return from USB.
    const auto end = 90 * 24 * h;
    tracker.observe({ { 65 }, end, end, State::Home, end });
    require(store.finish(store.capture(tracker)), "No complete USB history");
    sql(path, "CREATE TABLE writes(n INTEGER)");
    sql(path, "INSERT INTO writes VALUES(0)");
    sql(path,
        "CREATE TRIGGER inserts AFTER INSERT ON battery_hourly BEGIN UPDATE writes SET n=n+1; END");
    store.storageReleased();
    tracker.observe({ { 65 }, end + h / 4, end + h / 4, State::Home, end + h / 4 });
    require(store.finish(store.capture(tracker))
                    && sql(path, "SELECT count(*) FROM battery_hourly") == Tracker::historyHours
                    && sql(path, "SELECT n FROM writes") == 1,
            "Remount rewrote earlier hours to add one new hour");
}

void historyReadDuringSleep()
{
    QTemporaryDir dir;
    require(dir.isValid(), "No asynchronous history profile");
    QSemaphore started, release;
    int replies = 0;
    int completedReads = 0;
    const auto stale = [](bool, BatteryUsage) {
        require(false, "Cancelled read refreshed the GUI");
    };
    const auto fresh = [&](bool ok, BatteryUsage) {
        require(ok && QThread::currentThread() == QCoreApplication::instance()->thread(),
                "History reply unavailable or off the GUI thread");
        ++replies;
    };
    {
        History store(dir.path(), [&](const History::Operation &op) {
            started.release();
            require(release.tryAcquire(1, 5000), "Read did not leave the storage gate");
            const bool read = op();
            if (read)
                ++completedReads;
            return read;
        });
        store.requestPrevious(stale);
        require(started.tryAcquire(1, 5000), "No history read");
        store.pause();
        require(flushDiagnostics(1000), "A history read delayed the sleep flush");
        // Request again after wake while the cancelled read still owns the worker.
        store.requestPrevious(stale);
        store.requestPrevious(fresh);
        release.release(2);
    }
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    require(replies == 1 && started.available() == 1, "Expected one shared refresh after wake");
    require(completedReads == 1, "Cancelled read accessed storage after sleep");

    // A save on the same worker proves the reply is queued before sleep.
    Tracker tracker;
    QSemaphore operations;
    History store(dir.path(), [&](const History::Operation &op) {
        operations.release();
        return op();
    });
    store.requestPrevious(stale);
    tracker.observe({ { 80 }, 0, 0, State::Home, 0 });
    store.consider(tracker);
    tracker.observe({ { 79 }, 900000, 900000, State::Home, 900000 });
    store.consider(tracker);
    require(operations.tryAcquire(2, 5000), "Read and subsequent save did not run");
    store.pause();
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
}

// Hold an optional save behind a fake USB gate. The GUI can still observe,
// enter sleep and cancel the batch without waiting for the worker.
void passive()
{
    QTemporaryDir dir;
    require(dir.isValid(), "No passive profile");
    Tracker tracker;
    QSemaphore started, release;
    const auto file = dir.path() + "/battery.sqlite";
    {
        History store(dir.path(), [&](const History::Operation &op) {
            require(QThread::currentThread() != QCoreApplication::instance()->thread(),
                    "SQLite ran on the GUI thread");
            started.release();
            require(release.tryAcquire(1, 5000), "Storage job did not leave the USB gate");
            return op();
        });
        const auto signal = [&](int minute, int percent, State state) {
            tracker.observe({ { percent }, minute * 60000, minute * 60000, state, minute * 60000 });
            store.consider(tracker);
        };
        signal(0, 100, State::Home);
        signal(1, 98, State::Home);
        signal(60, 98, State::Sleep);
        require(!started.available() && !QFile::exists(file), "Sleep or noisy gauge queued IO");
        signal(61, 97, State::Home);
        require(started.tryAcquire(1, 5000), "No awake batch");
        signal(121, 94, State::BuiltIn);
        store.requestPrevious(
                [](bool, BatteryUsage) { require(false, "Paused read reached the GUI"); });
        store.pause();
        BatteryUsage unavailable;
        require(!store.previous(unavailable),
                "Battery information waited for the stalled battery writer");
        require(store.writeDiagnostics().value("attempts").toInt() == 0,
                "A blocked worker reported a completed write");
        require(!storage::writerBusy() && !started.available(), "Battery blocked standby");
        release.release();
    }
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    require(!started.available(), "A queued read started during sleep");
    require(!QFile::exists(file), "A paused batch touched storage");
    {
        History blocked(dir.path(), [](const History::Operation &) { return false; });
        blocked.consider(tracker);
        tracker.observe({ { 94, true }, 8000000, 8000000, State::Other, 8000000 });
        blocked.consider(tracker);
    }
    require(!QFile::exists(file), "Revoked storage permit ignored");
    {
        History awake(dir.path(), allow);
        awake.consider(tracker);
        tracker.observe({ { 95 }, 9000000, 9000000, State::Home, 9000000 });
        awake.consider(tracker);
    }
    BatteryUsage totals;
    require(reload(dir.path(), totals) && totals.chargingMilliseconds == 1000000
                    && sql(dir.path(), "SELECT count(*) FROM battery_samples WHERE charging=1")
                            == 1,
            "Power transition did not save off the standby path");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QTemporaryDir directory;
    require(directory.isValid(), "No temporary profile");
    chargeGauge();
    archivedTimeline();
    timelineContinuity();
    tracking();
    batteryOnly();
    boundaries();
    chargingBreaks();
    debuggingConnections();
    usbCharging();
    delayedReading();
    activities();
    QTemporaryDir rolling;
    require(rolling.isValid(), "No temporary history");
    estimates(rolling.path());
    QTemporaryDir forecast;
    require(forecast.isValid(), "No temporary forecast");
    readingForecast(forecast.path());
    forecastBoundaries();
    clockCorrections();
    clockJumpCollision();
    correctedForecast();
    timeline();
    history(directory.path());
    migration();
    saveIntervals();
    chargingInterval();
    reconnect();
    retryBatch();
    incrementalHistory();
    remount();
    historyReadDuringSleep();
    passive();
}
