#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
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
} // namespace kobalt::activity_ui
