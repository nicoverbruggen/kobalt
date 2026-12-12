#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
// Bars for the days of a week, today filled and the days still to come as a
// dashed baseline, with the time above each bar and the day below.
class WeekBars final : public QWidget
{
public:
    explicit WeekBars(QWidget *parent);
    void setWeek(const QVector<qint64> &values, int todayIndex);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<qint64> week;
    int today = -1;
};

// The days of a month from Monday to Sunday, shaded by reading time, with
// today outlined and the days still to come dashed.
class MonthGrid final : public QWidget
{
public:
    MonthGrid(QWidget *parent, bool colorDisplay);
    void setMonth(const QDate &first, const QMap<QDate, qint64> &values, const QDate &now,
                  const QDate &since);
    int minimumHeight() const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const bool colorDisplay;
    QDate month, today;
    QMap<QDate, qint64> days;
    int headerHeight() const;
    static int durationRowHeight(int textHeight);
};

// "Less", the five shades and "More".
class ShadeLegend final : public QWidget
{
public:
    ShadeLegend(QWidget *parent, bool colorDisplay);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const bool colorDisplay;
};

// Every week of the year as a column of seven days, with month initials below.
class YearStrip final : public QWidget
{
public:
    YearStrip(QWidget *parent, bool colorDisplay);
    int preferredHeight(int availableWidth) const;
    int setYear(const QMap<QDate, qint64> &values, const QDate &now, const QDate &since);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const bool colorDisplay;
    QMap<QDate, qint64> days;
    QDate today, first;
    int readingDays = 0;
    int weekCount() const;
    int widthStep(int availableWidth) const;
    int labelHeight() const;
};

// Reading time by hour of the day, the busiest two hours filled.
class HourBars final : public QWidget
{
public:
    explicit HourBars(QWidget *parent);
    void setHours(const QVector<qint64> &values, int peak);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<qint64> hours;
    int busiest = -1;
};

// Milestones in a grid. `named` puts the kind under each shape; a page that
// groups them by kind leaves it out. A milestone ahead shows its progress.
class Badges final : public QWidget
{
public:
    explicit Badges(QWidget *parent, const QString &name = QStringLiteral("activityMilestones"));
    // A badge's column: room for the shape and for the widest count below it, so
    // counts never run together at a large text size.
    static int columnWidth(const QVector<activity::Milestone> &milestones);
    void setMilestones(const QVector<activity::Milestone> &values, int columnCount, bool names);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<activity::Milestone> milestones;
    int columns = 4;
    bool named = true;
};

// The open book's progress after each day it was read, a dashed line from
// today to the end at the recent pace, and the time per day for other books.
class BookChart final : public QWidget
{
public:
    // The height that leaves a readable plot below the labels at this text size.
    static int minimumHeight();
    explicit BookChart(QWidget *parent);
    // Percent at the end of each reading day, oldest first, and the projected
    // finish date or an invalid date.
    void setProgress(const QVector<QPair<QDate, int>> &values, const QDate &now,
                     const QDate &finish, const QString &hint);
    void setDays(const QMap<QDate, qint64> &values, const QDate &now, const QString &hint = {});

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<QPair<QDate, int>> points;
    QMap<QDate, qint64> days;
    QDate today, end;
    QString forecastHint;
    // Keep the caption above the plot, even when the hint wraps on a narrow screen.
    int paintForecastCaption(QPainter &painter, const QString &text, int bottom) const;
    void paintProgress(QPainter &painter);
    void paintDays(QPainter &painter);
};
} // namespace kobalt::activity_ui
