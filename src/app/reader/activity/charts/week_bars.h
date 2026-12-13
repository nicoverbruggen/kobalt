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
} // namespace kobalt::activity_ui
