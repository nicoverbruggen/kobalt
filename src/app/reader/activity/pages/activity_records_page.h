#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"
#include "app/reader/activity/charts/hour_bars.h"
#include "app/reader/activity/charts/badges.h"
#include "activity_link_row.h"

namespace kobalt {
class ActivityRecordsPage final : public ActivityPage
{
    class RecordRow;

public:
    explicit ActivityRecordsPage(QWidget *parent);

    std::function<void()> allRequested;

    void setSummary(const activity::Summary &summary, const ActivityRecords &) override;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    ui::ListHeader *hoursBand, *recordsBand, *milestonesBand;
    QString hoursDetail;

    // The band keeps its title. The busiest hours give way when both do not
    // fit, as in the landscape column at 150% text.
    void fitHoursBand();

    activity_ui::HourBars *hours;
    QVector<RecordRow *> records;
    activity_ui::Badges *badges;
    LinkRow *all;
    QVector<activity::Milestone> picks;

    int recordHeight() const;

    void arrange();

    void paintEvent(QPaintEvent *event) override;
};
} // namespace kobalt
