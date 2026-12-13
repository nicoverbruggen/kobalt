#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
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
