#pragma once
#include "activity_page.h"

namespace kobalt {
namespace ui {
class PagerBar;
} // namespace ui

namespace activity_ui {
class MonthGrid;
class ShadeLegend;
class YearStrip;
} // namespace activity_ui

class ActivityCalendar final : public ActivityPage
{
public:
    ActivityCalendar(QWidget *parent, bool colorDisplay);
    void reset();
    void setSummary(const activity::Summary &value, const ActivityRecords &) override;

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }

    void paintEvent(QPaintEvent *) override;

private:
    activity::Summary summary;
    QDate shown;
    ui::PagerBar *months;
    StatsCell *streak, *longest, *month;
    activity_ui::MonthGrid *grid;
    activity_ui::ShadeLegend *legend;
    ui::ListHeader *yearBand;
    activity_ui::YearStrip *year;

    QDate firstMonth() const;
    int monthIndex(const QDate &date) const;
    void step(int direction);
    void showMonth();
    void arrange();
};
} // namespace kobalt
