#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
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
} // namespace kobalt::activity_ui
