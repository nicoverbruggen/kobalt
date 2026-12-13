#pragma once
#include "reading/reading_activity.h"
#include "ui/style/theme.h"
#include <QWidget>
#include <array>

namespace kobalt::activity_ui {
struct CalendarColors
{
    const ui::ThemeColors &theme;
    std::array<QColor, 5> shades;
    bool colored;
};

QString chartValue(const QString &label, const QString &value);
QString chartDuration(qint64 milliseconds);
QString chartDates(QDate first, QDate last);
QString dailyValues(const QMap<QDate, qint64> &days, QDate first, QDate last);
QString shortDuration(qint64 milliseconds);
QString compactDuration(qint64 milliseconds);
int level(qint64 milliseconds);
CalendarColors calendarColors(const QWidget *widget, bool colorDisplay, bool strong = false);
} // namespace kobalt::activity_ui
