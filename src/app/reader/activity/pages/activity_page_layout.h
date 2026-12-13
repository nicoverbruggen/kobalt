#pragma once
#include <QWidget>

namespace kobalt::activity_ui {
QString clock(qint64 utc);
QString authorCaption(const QString &author);
int drawFigure(QPainter *painter, int right, int baseline, qint64 milliseconds, int pixels,
               const QColor &color);
int rowHeight(int design, int lines);
void prepareRows(QWidget *page);
} // namespace kobalt::activity_ui
