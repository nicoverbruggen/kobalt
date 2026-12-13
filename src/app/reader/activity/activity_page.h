#pragma once
#include "reading/reading_activity.h"
#include "ui/style/metrics.h"
#include <QWidget>

class QPainter;

namespace kobalt {
namespace ui {
class ListHeader;
} // namespace ui

class StatsCell;

class ActivityPage : public QWidget
{
public:
    explicit ActivityPage(QWidget *parent) : QWidget(parent) { }

    virtual void setSummary(const activity::Summary &, const ActivityRecords &) { }

protected:
    QVector<StatsCell *> cells;
    int columns = 3;

    bool wideLayout() const { return width() > height(); }

    ui::ListHeader *band(const QString &name);
    static void setBand(ui::ListHeader *header, const QString &left, const QString &right = {});
    static void setDuration(StatsCell *cell, qint64 milliseconds, const QString &detail);
    static int placeCells(const QVector<StatsCell *> &cells, int top, int width, int columns,
                          int origin = 0, int height = ui::metrics::chapters::cellHeight);
    void paintVerticalRule(QPainter &painter, int x, int top, int bottom) const;
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt
