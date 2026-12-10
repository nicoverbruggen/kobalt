#include "activity_days.h"

namespace kobalt::activity {
QDate localDate(qint64 utcMilliseconds)
{
    return QDateTime::fromMSecsSinceEpoch(utcMilliseconds).date();
}

QDate weekStart(const QDate &date)
{
    return date.addDays(1 - date.dayOfWeek());
}

QMap<QDate, qint64> readingDays(const ActivityRecords &records, const QDate &today,
                                const QMap<QDate, qint64> &unsaved)
{
    auto days = records.days;
    // Old sessions can share an upgrade date with newly recorded time. Compare
    // them only with the anonymous totals from older builds.
    QMap<QDate, qint64> legacy, certain;
    for (const auto &session : records.sessions) {
        if (!session.hours.isEmpty()
            || session.overviewObservation != ActivitySession::Observation::None)
            continue;
        visitHours(session, [&](const QDate &date, int, qint64 milliseconds) {
            legacy[date] += milliseconds;
            if (localDate(session.started) == localDate(session.observed))
                certain[date] += milliseconds;
        });
    }
    for (auto it = legacy.cbegin(); it != legacy.cend(); ++it) {
        const auto recorded = records.recordedDays.value(it.key());
        const auto anonymous = records.days.value(it.key()) - recorded;
        days[it.key()] =
                recorded + (anonymous ? qMax(anonymous, certain.value(it.key())) : it.value());
    }
    for (auto it = unsaved.cbegin(); it != unsaved.cend(); ++it)
        days[it.key()] += it.value();
    // Nothing after today belongs to the summary, even after a clock change.
    for (auto it = days.upperBound(today); it != days.end();)
        it = days.erase(it);
    return days;
}
} // namespace kobalt::activity
