#pragma once
#include "activity_records.h"
#include <QDateTime>

namespace kobalt::activity {
// A day counts as a reading day from one minute of reading.
inline constexpr qint64 readingDayMinimum = 60 * 1000;

// The local date of a UTC time in milliseconds.
QDate localDate(qint64 utcMilliseconds);
// Monday of the week that contains `date`.
QDate weekStart(const QDate &date);

QMap<QDate, qint64> readingDays(const ActivityRecords &records, const QDate &today,
                                const QMap<QDate, qint64> &unsaved);

// Older sessions only recorded their total duration. Use their starting
// time to estimate the local hours when actual observations are unavailable.
template <typename Visit>
void visitHours(const ActivitySession &session, Visit visit)
{
    if (!session.hours.isEmpty()) {
        for (auto day = session.hours.cbegin(); day != session.hours.cend(); ++day)
            for (auto hour = day.value().cbegin(); hour != day.value().cend(); ++hour)
                visit(day.key(), hour.key(), hour.value());
        return;
    }
    qint64 left = session.milliseconds;
    auto cursor = QDateTime::fromMSecsSinceEpoch(session.started);
    while (left > 0) {
        const auto time = cursor.time();
        const qint64 hourLeft =
                qint64(60 - time.minute()) * 60000 - time.second() * 1000 - time.msec();
        const qint64 used = qMax<qint64>(1, qMin(left, hourLeft));
        visit(cursor.date(), time.hour(), used);
        left -= used;
        cursor = cursor.addMSecs(used);
    }
}
} // namespace kobalt::activity
