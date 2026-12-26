#include "reading_activity.h"
#include <QDateTime>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace kobalt::activity {
bool countsAsSession(const ActivitySession &session)
{
    return session.milliseconds >= sessionMinimum;
}

namespace {
QDate monthOf(const QDate &date)
{
    return QDate(date.year(), date.month(), 1);
}

void add(BookTotal &total, const ActivitySession &session, qint64 milliseconds)
{
    if (total.book.isEmpty()) {
        total.book = session.book;
        total.first = session.started;
    }
    if (countsAsSession(session)) {
        total.milliseconds += milliseconds;
        ++total.sessions;
    }
    total.first = qMin(total.first, session.started);
    total.last = qMax(total.last, session.observed);
}

bool ownsProgress(const ActivitySession &session, const ActivityRecords &records)
{
    const auto key = records.progressBooks.constFind(session.identity);
    return key == records.progressBooks.cend() || *key == session.book;
}

void describe(BookTotal &total, const ActivitySession &session, const ActivityRecords &records)
{
    // The newest snapshot names and finds the book, as it is shown now.
    total.identity = session.identity;
    total.sourceKey = session.sourceKey;
    total.title = session.title;
    total.author = session.author;
    if (ownsProgress(session, records)) {
        total.percent = records.percent.value(total.identity, -1);
        total.finished = records.finished.contains(total.identity);
    }
}

// Reading days in order, and the longest run of consecutive ones.
QVector<Streak> streaks(const QMap<QDate, qint64> &days)
{
    QVector<Streak> runs;
    for (auto it = days.cbegin(); it != days.cend(); ++it) {
        if (it.value() < readingDayMinimum)
            continue;
        if (!runs.isEmpty() && runs.last().last.addDays(1) == it.key()) {
            runs.last().last = it.key();
            ++runs.last().days;
        } else {
            runs.append({ 1, it.key(), it.key() });
        }
    }
    return runs;
}

Caption captionForDays(const QMap<QDate, qint64> &days, const QDate &today)
{
    Caption caption;
    caption.todayMilliseconds = days.value(today);
    const auto end = caption.todayMilliseconds >= readingDayMinimum ? today : today.addDays(-1);
    for (auto date = end; days.value(date) >= readingDayMinimum; date = date.addDays(-1)) {
        caption.current.first = date;
        ++caption.current.days;
    }
    if (caption.current.days > 0)
        caption.current.last = end;
    return caption;
}
} // namespace

Caption summarizeCaption(const ActivityRecords &records, const QDate &today,
                         const QMap<QDate, qint64> &unsaved)
{
    return captionForDays(readingDays(records, today, unsaved), today);
}

static Summary daySummary(const ActivityRecords &records, const QDate &today,
                          const QMap<QDate, qint64> &unsaved)
{
    Summary summary;
    summary.today = today;
    summary.days = readingDays(records, today, unsaved);
    const auto caption = captionForDays(summary.days, today);
    summary.todayMilliseconds = caption.todayMilliseconds;
    summary.current = caption.current;

    for (auto it = summary.days.cbegin(); it != summary.days.cend(); ++it) {
        summary.totalMilliseconds += it.value();
        if (it.value() >= readingDayMinimum) {
            ++summary.daysRead;
            if (!summary.since.isValid())
                summary.since = it.key();
        }
        if (it.value() > summary.bestDay) {
            summary.bestDay = it.value();
            summary.bestDayDate = it.key();
        }
    }
    if (summary.since.isValid())
        summary.daysSince = int(summary.since.daysTo(today)) + 1;

    const auto runs = streaks(summary.days);
    for (const auto &run : runs)
        if (run.days > summary.longest.days)
            summary.longest = run;

    const auto monday = weekStart(today);
    for (int day = 0; day < 7; ++day) {
        const auto date = monday.addDays(day);
        const qint64 value = date > today ? -1 : summary.days.value(date);
        summary.week.append(value);
        summary.weekMilliseconds += qMax<qint64>(0, value);
    }

    return summary;
}

using LatestSessions = QHash<QString, const ActivitySession *>;

static LatestSessions latestSessions(const ActivityRecords &records, const QDate &today)
{
    LatestSessions latest;
    for (const auto &session : records.sessions)
        if (localDate(session.started) <= today)
            latest.insert(session.book, &session);
    return latest;
}

static QHash<QString, QString> bookGroups(const LatestSessions &latest)
{
    // Use the newest metadata for each stored key. Missing titles or authors
    // cannot identify a work, so those keys keep their own rows.
    QMap<QPair<QString, QString>, QString> namedBooks;
    QHash<QString, QString> groupFor;
    for (auto it = latest.cbegin(); it != latest.cend(); ++it) {
        const auto title = it.value()->title.simplified();
        const auto author = it.value()->author.simplified();
        if (title.isEmpty() || author.isEmpty()) {
            groupFor.insert(it.key(), it.key());
            continue;
        }
        auto &group = namedBooks[qMakePair(title, author)];
        if (group.isEmpty())
            group = it.key();
        groupFor.insert(it.key(), group);
    }
    return groupFor;
}

static void bookAndWordCounts(const ActivityRecords &records, Summary &summary)
{
    summary.finished = records.finished.size();
    QSet<QString> reading;
    for (const auto &session : records.sessions)
        if (ownsProgress(session, records) && !records.finished.contains(session.identity)) {
            const int percent = records.percent.value(session.identity, -1);
            if (percent > 0 && percent < 100)
                reading.insert(session.identity);
        }
    summary.inProgress = reading.size();

    summary.words = records.words;
    summary.wordsThisWeek = records.wordsThisWeek;
}

Summary summarizeOverview(const ActivityRecords &records, const QDate &today,
                          const QMap<QDate, qint64> &unsaved)
{
    auto summary = daySummary(records, today, unsaved);
    LatestSessions latest;
    const auto month = monthOf(today);
    QSet<QString> allBooks, monthBooks, todayBooks;
    qint64 sessionTime = 0;
    for (const auto &session : records.sessions) {
        if (localDate(session.started) > today)
            continue;
        latest.insert(session.book, &session);
        if (!countsAsSession(session))
            continue;
        ++summary.sessions;
        sessionTime += session.milliseconds;
        allBooks.insert(session.book);
        using Observation = ActivitySession::Observation;
        bool inMonth = session.overviewObservation >= Observation::ThisMonth;
        bool onDay = session.overviewObservation == Observation::Today;
        if (session.overviewObservation == Observation::None) {
            // Legacy sessions carry active time but no observations. Use the same
            // local-hour split as full Activity, including across midnight.
            visitHours(session, [&](const QDate &date, int, qint64) {
                inMonth |= date >= month && date <= today;
                onDay |= date == today;
            });
        }
        if (inMonth)
            monthBooks.insert(session.book);
        if (onDay) {
            ++summary.todaySessions;
            todayBooks.insert(session.book);
        }
    }
    const auto groups = bookGroups(latest);
    const auto countGroups = [&](const QSet<QString> &books) {
        QSet<QString> unique;
        for (const auto &book : books)
            unique.insert(groups.value(book));
        return unique.size();
    };
    summary.averageSession = summary.sessions ? sessionTime / summary.sessions : 0;
    summary.books = countGroups(allBooks);
    summary.booksThisMonth = countGroups(monthBooks);
    summary.todayBooks = countGroups(todayBooks);
    bookAndWordCounts(records, summary);
    return summary;
}

Summary summarize(const ActivityRecords &records, const QDate &today,
                  const QMap<QDate, qint64> &unsaved)
{
    auto summary = daySummary(records, today, unsaved);
    summary.hours = QVector<qint64>(24, 0);
    QSet<QString> todayBooks, allBooks, monthBooks, bestDayBooks;
    QMap<QDate, QHash<QString, BookTotal>> months;
    QHash<QString, BookTotal> hiddenBooks;
    qint64 sessionTime = 0;
    const auto latest = latestSessions(records, today);
    const auto groupFor = bookGroups(latest);
    for (const auto &session : records.sessions) {
        const auto date = localDate(session.started);
        if (date > today)
            continue;
        const auto group = groupFor.value(session.book);
        const bool counted = countsAsSession(session);
        QMap<QDate, qint64> monthTime;
        if (!counted)
            monthTime.insert(monthOf(date), 0);
        bool readToday = false;
        visitHours(session, [&](const QDate &day, int hour, qint64 milliseconds) {
            if (day > today)
                return;
            monthTime[monthOf(day)] += milliseconds;
            if (!counted)
                return;
            summary.hours[hour] += milliseconds;
            if (day == today) {
                readToday = true;
                todayBooks.insert(group);
            }
            if (monthOf(day) == monthOf(today))
                monthBooks.insert(group);
            if (day == summary.bestDayDate)
                bestDayBooks.insert(group);
        });
        const bool hidden = records.hidden.contains(session.book);
        if (hidden)
            add(hiddenBooks[session.book], session, session.milliseconds);
        else
            for (auto month = monthTime.cbegin(); month != monthTime.cend(); ++month)
                add(months[month.key()][session.book], session, month.value());
        if (!counted)
            continue;
        ++summary.sessions;
        sessionTime += session.milliseconds;
        allBooks.insert(group);
        if (readToday)
            ++summary.todaySessions;
        if (session.milliseconds > summary.longestSession) {
            summary.longestSession = session.milliseconds;
            summary.longestSessionDate = date;
            summary.longestSessionTitle = hidden ? QString() : session.title;
        }
    }
    summary.todayBooks = todayBooks.size();
    summary.books = allBooks.size();
    summary.booksThisMonth = monthBooks.size();
    summary.bestDayBooks = bestDayBooks.size();
    summary.averageSession = summary.sessions ? sessionTime / summary.sessions : 0;

    for (auto it = months.cend(); it != months.cbegin();) {
        --it;
        MonthBooks month;
        month.month = it.key();
        QHash<QString, QVector<BookTotal>> groups;
        for (auto book : it.value()) {
            describe(book, *latest.value(book.book), records);
            month.milliseconds += book.milliseconds;
            groups[groupFor.value(book.book)].append(book);
        }
        for (auto copies : groups) {
            std::sort(copies.begin(), copies.end(),
                      [](const BookTotal &left, const BookTotal &right) {
                          return left.last != right.last ? left.last > right.last
                                                         : left.book < right.book;
                      });
            auto row = copies.first();
            if (copies.size() > 1) {
                month.copies.insert(row.book, copies);
                for (int index = 1; index < copies.size(); ++index) {
                    row.milliseconds += copies[index].milliseconds;
                    row.sessions += copies[index].sessions;
                    row.first = qMin(row.first, copies[index].first);
                }
            }
            month.books.append(row);
        }
        std::sort(month.books.begin(), month.books.end(),
                  [](const BookTotal &left, const BookTotal &right) {
                      if (left.last != right.last)
                          return left.last > right.last;
                      return left.title != right.title ? left.title < right.title
                                                       : left.book < right.book;
                  });
        summary.months.append(month);
    }

    for (auto book : hiddenBooks) {
        describe(book, *latest.value(book.book), records);
        summary.hiddenBooks.append(book);
    }
    std::sort(summary.hiddenBooks.begin(), summary.hiddenBooks.end(),
              [](const BookTotal &left, const BookTotal &right) {
                  return left.last != right.last ? left.last > right.last
                                                 : left.title < right.title;
              });

    bookAndWordCounts(records, summary);

    const int hours = int(summary.totalMilliseconds / 3600000);
    // Each kind has a ladder of targets. Activity shows the next and the last
    // reached of each kind, and all of them on their own page.
    using Kind = Milestone::Kind;
    const QVector<QPair<Kind, QVector<int>>> ladders{
        { Kind::Books, { 1, 5, 10, 25, 50, 100 } },
        { Kind::Hours, { 10, 25, 50, 100, 250, 500, 1000 } },
        { Kind::Streak, { 7, 14, 30, 60, 100, 365 } },
        { Kind::DaysRead, { 30, 100, 200, 365, 1000 } },
    };
    for (const auto &ladder : ladders) {
        const int value = ladder.first == Kind::Books ? summary.finished
                : ladder.first == Kind::Hours         ? hours
                : ladder.first == Kind::Streak        ? summary.longest.days
                                                      : summary.daysRead;
        for (const int target : ladder.second)
            summary.milestones.append({ ladder.first, target, value });
    }
    return summary;
}

QVector<ActivitySession> bookSessions(const ActivityRecords &records, const QString &book,
                                      const QDate &today)
{
    QVector<ActivitySession> sessions;
    // Qt 5.2's QVector has no reverse iterators.
    for (int index = records.sessions.size() - 1; index >= 0; --index) {
        const auto &session = records.sessions[index];
        if (session.book == book && countsAsSession(session) && localDate(session.started) <= today)
            sessions.append(session);
    }
    return sessions;
}

QMap<QDate, qint64> bookDays(const ActivityRecords &records, const QString &book,
                             const QDate &today, bool includeShortSessions)
{
    QMap<QDate, qint64> days;
    for (const auto &session : records.sessions)
        if (session.book == book && (includeShortSessions || countsAsSession(session))
            && localDate(session.started) <= today)
            visitHours(session, [&](const QDate &day, int, qint64 milliseconds) {
                if (day <= today)
                    days[day] += milliseconds;
            });
    return days;
}

QDate bookFinishDate(const QMap<QDate, qint64> &days, const QDate &today, int percent,
                     qint64 remainingMilliseconds)
{
    if (!today.isValid() || remainingMilliseconds <= 0)
        return {};

    constexpr int earlyPercent = 10;
    // A three-reading-day half-life, rounded to thousandths, newest first.
    constexpr std::array<int, 3> weights = { 1000, 794, 630 };
    std::array<double, weights.size()> times{};
    QDate newest, oldest;
    int count = 0;
    for (auto it = days.lowerBound(today); it != days.cbegin() && count < int(times.size());) {
        --it;
        if (it.value() < readingDayMinimum)
            continue;
        if (!count)
            newest = it.key();
        oldest = it.key();
        times[count++] = double(it.value());
    }
    if (count < 2 && percent < earlyPercent)
        return {};
    if (!count) {
        // At 10%, today's partial reading can seed the date until a day is complete.
        const auto current = days.value(today);
        if (current < readingDayMinimum)
            return {};
        times[count++] = double(current);
    }

    // The shorter day serves as the reference when there are only two days.
    auto sorted = times;
    std::sort(sorted.begin(), sorted.begin() + count);
    const double cap = 1.25 * sorted[(count - 1) / 2];
    double weightedTime = 0;
    int totalWeight = 0;
    for (int index = 0; index < count; ++index) {
        weightedTime += qMin(times[index], cap) * weights[index];
        totalWeight += weights[index];
    }

    // Use gaps between reading dates to turn reading days into calendar days.
    const double span = count > 1 ? double(oldest.daysTo(newest)) : 1.0;
    const int intervals = qMax(1, count - 1);
    const double calendarDays = std::ceil(remainingMilliseconds * double(totalWeight) * span
                                          / (weightedTime * intervals));
    if (calendarDays > std::numeric_limits<int>::max())
        return {};
    return today.addDays(qMax(1, int(calendarDays)));
}

BookTotal bookTotal(const ActivityRecords &records, const QString &book, const QDate &today)
{
    BookTotal total;
    const ActivitySession *latest = nullptr;
    for (const auto &session : records.sessions) {
        if (session.book != book || localDate(session.started) > today)
            continue;
        latest = &session;
        add(total, session, session.milliseconds);
    }
    if (latest)
        describe(total, *latest, records);
    return total;
}
} // namespace kobalt::activity
