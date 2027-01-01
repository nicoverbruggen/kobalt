#pragma once
#include <QtGlobal>
#include <QVector>
#include <algorithm>
#include <functional>

namespace kobalt {
struct BatteryPoint
{
    enum class Interval { Awake, Sleep, Unknown };
    qint64 utc;
    int percent;
    Interval preceding;
    bool charging = false;
};

struct BatteryUsage
{
    struct Period
    {
        qint64 milliseconds = 0;
        double points = 0;
    };

    Period reading, home, builtIn, store, other, standby, sleep;
    double mixedPoints = 0;
    // Standby already belongs to the foreground activity. Older records
    // counted it separately and cannot identify the screen retroactively.
    qint64 separateStandby = 0;
    qint64 chargingMilliseconds = 0;

    struct Hour
    {
        qint64 start = -1;
        qint64 observed = 0;
        double points = 0;
        // Earlier records have device drain but no reading duration.
        qint64 reading = -1;
    };

    static constexpr qint64 hour = 3600000;
    // Keep an older observation as evidence of elapsed time when the first
    // and last hours of the 30-day window are both partial.
    static constexpr int retainedHours = 30 * 24 + 2;
    QVector<Hour> hours;
    QVector<BatteryPoint> samples;
    qint64 until = -1;

    struct Estimate
    {
        qint64 observed = 0;
        double daily = 0;
        qint64 remaining = -1;
        qint64 reading = 0, tracked = 0, readingLeft = -1;
    };

    Estimate estimate(int days, int percent) const
    {
        constexpr auto day = 24 * hour;
        const auto start = until - days * day;
        Estimate result;
        double loss = 0;
        bool elapsed = false;
        for (const auto &bin : hours) {
            // A partial first hour may have started late. Do not round it
            // down and show a forecast before the period has elapsed.
            if (bin.observed && bin.start + hour - bin.observed <= start)
                elapsed = true;
            if (bin.start >= until || bin.start + hour <= start)
                continue;
            // After a clock correction the newest hour can contain readings
            // past the end of the window. Clip both partial hours.
            const auto overlap = qMin(bin.start + hour, until) - qMax(bin.start, start);
            const auto part = qMin(bin.observed, overlap);
            result.observed += part;
            if (bin.observed)
                loss += bin.points * part / bin.observed;
            if (bin.observed && bin.reading >= 0) {
                result.tracked += part;
                result.reading += bin.reading * part / bin.observed;
            }
        }
        // A short sample should not stand in for a longer period. Allow gaps
        // for charging, but require three quarters of the window on battery.
        const auto minimum = days * day * 3 / 4;
        if (elapsed && result.observed >= minimum && loss >= 2 - 1e-8) {
            result.daily = loss * day / result.observed;
            if (percent >= 0) {
                result.remaining = qRound64(percent * day / result.daily);
                // Reading is part of the projected runtime at the same usage mix.
                if (result.tracked >= minimum && result.reading >= hour)
                    result.readingLeft =
                            qRound64(double(result.remaining) * result.reading / result.tracked);
            }
        }
        return result;
    }

    qint64 duration() const
    {
        return reading.milliseconds + home.milliseconds + builtIn.milliseconds + store.milliseconds
                + other.milliseconds + separateStandby + sleep.milliseconds;
    }

    double used() const
    {
        return reading.points + home.points + builtIn.points + store.points + other.points
                + standby.points + sleep.points + mixedPoints;
    }

    void addTotals(const BatteryUsage &more)
    {
        const auto append = [](Period &a, Period b) {
            a.milliseconds += b.milliseconds;
            a.points += b.points;
        };
        append(reading, more.reading);
        append(home, more.home);
        append(builtIn, more.builtIn);
        append(store, more.store);
        append(other, more.other);
        append(standby, more.standby);
        append(sleep, more.sleep);
        mixedPoints += more.mixedPoints;
        separateStandby += more.separateStandby;
        chargingMilliseconds += more.chargingMilliseconds;
    }

    void add(const BatteryUsage &more)
    {
        addTotals(more);
        if (!more.hours.isEmpty()) {
            const bool combine = !hours.isEmpty();
            hours += more.hours;
            if (combine)
                combineHours();
        }
        if (more.until >= 0)
            until = more.until;
    }

private:
    // A restart can split an hour between the archive and the live session.
    // Apply the archive's rules before clipping the hour to a forecast window.
    void combineHours()
    {
        std::sort(hours.begin(), hours.end(),
                  [](const Hour &a, const Hour &b) { return a.start < b.start; });
        int count = 0;
        for (const auto &bin : hours) {
            if (!count || hours[count - 1].start != bin.start) {
                hours[count++] = bin;
                continue;
            }
            auto &sum = hours[count - 1];
            sum.observed = qMin(hour, sum.observed + bin.observed);
            sum.points += bin.points;
            sum.reading =
                    sum.reading < 0 || bin.reading < 0 ? -1 : qMin(hour, sum.reading + bin.reading);
        }
        hours.resize(count);
    }
};

using BatteryHistoryReply = std::function<void(bool, BatteryUsage)>;
using BatteryHistoryReader = std::function<void(BatteryHistoryReply)>;

struct BatteryReport
{
    int percent = -1;
    bool charging = false, fullyCharged = false, unplugged = false;
    BatteryUsage current, session;
    QVector<BatteryPoint> timeline;

    QVector<BatteryPoint> lastDay(const QVector<BatteryPoint> &saved) const
    {
        const auto now = session.until;
        const auto start = now - 24 * BatteryUsage::hour;
        QVector<BatteryPoint> result;
        int firstVisible = 0;
        // A checkpoint can contain the beginning of the live ring. Prefer
        // live samples from that timestamp onward, including unsaved changes.
        const auto append = [&](BatteryPoint point) {
            if (point.utc < 0 || point.utc > now)
                return;
            // A clock correction invalidates only the overlapping tail.
            while (!result.isEmpty() && point.utc < result.last().utc)
                result.remove(result.size() - 1);
            if (point.utc <= start)
                firstVisible = result.size();
            result.append(point);
        };
        for (const auto &point : saved)
            if (timeline.isEmpty() || point.utc < timeline.first().utc)
                append(point);
        for (const auto &point : timeline)
            append(point);
        // Measure before clipping. Saved history can include just one point before
        // the cutoff, so a long charge may still look shorter than a minute.
        smoothCharging(result, start);
        if (firstVisible)
            result.remove(0, firstVisible);
        // Keep the crossing segment of a long sleep or flat reading.
        if (!result.isEmpty() && result.first().utc < start) {
            if (result.size() == 1 || result[1].preceding == BatteryPoint::Interval::Unknown)
                result.remove(0);
            else {
                auto &a = result.first();
                const auto &b = result[1];
                a.percent +=
                        qRound(double(b.percent - a.percent) * (start - a.utc) / (b.utc - a.utc));
                a.utc = start;
            }
        }
        return result;
    }

private:
    static void smoothCharging(QVector<BatteryPoint> &points, qint64 start)
    {
        constexpr qint64 minute = 60000;
        QVector<bool> skip;
        int begin = -1, end = -1;
        // Apply the minimum duration to the whole group, including brief breaks.
        const auto finish = [&] {
            if (begin < 0)
                return;
            const bool show = points[end].utc - points[begin].utc >= minute;
            bool merged = false;
            for (int j = begin; j < end; ++j) {
                merged |= !points[j].charging;
                points[j].charging = show;
            }
            if (show && merged)
                smoothLine(points, begin, end, start, skip);
            begin = -1;
        };
        for (int i = 0; i + 1 < points.size(); ++i) {
            // Charging describes the next interval. Never bridge missing data.
            if (points[i + 1].preceding == BatteryPoint::Interval::Unknown) {
                finish();
                continue;
            }
            if (!points[i].charging)
                continue;
            if (begin >= 0 && points[i].utc - points[end].utc >= 5 * minute)
                finish();
            if (begin < 0)
                begin = i;
            end = i + 1;
        }
        finish();
        if (!skip.isEmpty()) {
            int kept = 0;
            for (int i = 0; i < points.size(); ++i)
                if (!skip[i])
                    points[kept++] = points[i];
            points.resize(kept);
        }
    }

    static void smoothLine(const QVector<BatteryPoint> &points, int begin, int end, qint64 start,
                           QVector<bool> &skip)
    {
        // Keep the range of slopes that pass within one percentage point of
        // every skipped reading. Anchor a new line when the trend changes.
        if (skip.isEmpty())
            skip.fill(false, points.size());
        int anchor = begin;
        double low = 0, high = 0;
        for (int i = begin + 1; i <= end; ++i) {
            if (points[i - 1].utc < start || points[i].utc == points[i - 1].utc
                || points[i].preceding != BatteryPoint::Interval::Awake) {
                anchor = i;
                continue;
            }
            if (i > anchor + 1) {
                const double slope = double(points[i].percent - points[anchor].percent)
                        / (points[i].utc - points[anchor].utc);
                if (slope >= low && slope <= high)
                    skip[i - 1] = true;
                else
                    anchor = i - 1;
            }
            const double elapsed = points[i].utc - points[anchor].utc;
            const int delta = points[i].percent - points[anchor].percent;
            const double lower = (delta - 1) / elapsed, upper = (delta + 1) / elapsed;
            low = i == anchor + 1 ? lower : qMax(low, lower);
            high = i == anchor + 1 ? upper : qMin(high, upper);
        }
    }
};
} // namespace kobalt
