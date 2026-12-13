#pragma once
#include "ui/style/metrics.h"
#include <QColor>
#include <QString>

class QDate;
class QFont;
class QLocale;
class QPainter;
class QWidget;

namespace kobalt::activity_ui {
constexpr qint64 minute = 60 * 1000, hour = 60 * minute;

// The catalog is English, so dates and day names are English on every device.
const QLocale &english();
QString day(const QDate &date, bool year = false);
// "42 min" or "6 h 10 min".
QString duration(qint64 milliseconds);
QString plural(const char *one, const char *many, qint64 count);

QColor mix(const QColor &paper, const QColor &ink, qreal amount);
QColor levelColor(const QColor &paper, const QColor &ink, int value, bool strong);
QColor levelColor(const QWidget *widget, int value, bool strong = false);

void drawCaption(QPainter &painter, const QRect &area, const QString &text, Qt::Alignment flags,
                 const QColor &color, int pixels = ui::metrics::chrome::captionText);
void drawText(QPainter &painter, const QRect &area, const QString &text, Qt::Alignment flags,
              const QFont &font, const QColor &color);
} // namespace kobalt::activity_ui
