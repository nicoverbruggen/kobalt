#include "activity_style.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QDate>
#include <QLocale>
#include <QPainter>
#include <QWidget>

namespace kobalt::activity_ui {
const QLocale &english()
{
    static const QLocale locale(QLocale::English, QLocale::UnitedStates);
    return locale;
}

QString day(const QDate &date, bool year)
{
    return english().toString(date, year ? QStringLiteral("d MMM yyyy") : QStringLiteral("d MMM"));
}

QString duration(qint64 milliseconds)
{
    const qint64 minutes = qMax<qint64>(0, (milliseconds + 30000) / minute);
    return minutes < 60 ? strings::get("stats.duration_minutes").arg(minutes)
                        : strings::get("stats.duration_hours").arg(minutes / 60).arg(minutes % 60);
}

QString plural(const char *one, const char *many, qint64 count)
{
    return strings::get(count == 1 ? one : many).arg(count);
}

QColor mix(const QColor &paper, const QColor &ink, qreal amount)
{
    return QColor::fromRgbF(paper.redF() + (ink.redF() - paper.redF()) * amount,
                            paper.greenF() + (ink.greenF() - paper.greenF()) * amount,
                            paper.blueF() + (ink.blueF() - paper.blueF()) * amount);
}

QColor levelColor(const QColor &paper, const QColor &ink, int value, bool strong)
{
    static const qreal soft[] = { 0, .12, .32, .62, 1 }, dark[] = { 0, .35, .55, .78, 1 };
    const int index = qBound(0, value, 4);
    return mix(paper, ink, strong ? dark[index] : soft[index]);
}

QColor levelColor(const QWidget *widget, int value, bool strong)
{
    return levelColor(widget->palette().color(QPalette::Window), ui::labelInk(widget), value,
                      strong);
}

void drawCaption(QPainter &painter, const QRect &area, const QString &text, Qt::Alignment flags,
                 const QColor &color, int pixels)
{
    painter.setFont(ui::captionFont(pixels));
    painter.setPen(color);
    ui::drawInterfaceText(painter, area, text, flags);
}

void drawText(QPainter &painter, const QRect &area, const QString &text, Qt::Alignment flags,
              const QFont &font, const QColor &color)
{
    painter.setFont(font);
    painter.setPen(color);
    ui::drawInterfaceText(painter, area, text, flags);
}
} // namespace kobalt::activity_ui
