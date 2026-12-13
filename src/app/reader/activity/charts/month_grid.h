#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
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
} // namespace kobalt::activity_ui
