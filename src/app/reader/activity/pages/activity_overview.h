#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"
#include "app/reader/activity/charts/week_bars.h"

namespace kobalt {
class ActivityOverview final : public ActivityPage
{
public:
    explicit ActivityOverview(QWidget *parent);

    void setSummary(const activity::Summary &summary, const ActivityRecords &) override;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    StatsCell *todayCell, *streakCell;
    ui::ListHeader *weekBand, *totalBand;
    activity_ui::WeekBars *week;
    QVector<StatsCell *> totals;

    // Six totals in a row, or three when a caption would not fit, as at a
    // large text size.
    int wideColumns() const;

    void arrange();

    void paintEvent(QPaintEvent *event) override;
};
} // namespace kobalt
