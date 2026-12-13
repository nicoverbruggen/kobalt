#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"
#include "app/reader/activity/charts/badges.h"

namespace kobalt {
class ActivityMilestones final : public ActivityPage
{
public:
    explicit ActivityMilestones(QWidget *parent);

    void resetPage();

    // The streaks let the streak line say whether the longest one is still
    // going, and if not, when it ended and what the current one is.
    void setMilestones(const QVector<activity::Milestone> &all, const activity::Streak &current,
                       const activity::Streak &longest);

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    QVector<ui::ListHeader *> bands;
    QVector<activity_ui::Badges *> ladders;
    QVector<QLabel *> phrases;
    ui::PagerBar *pager;
    int counts[4] = { 0, 0, 0, 0 };
    int columnWidths[4] = { 1, 1, 1, 1 };
    int page = 0;

    // Where the reader stands on a ladder and how far the next milestone is:
    // "You've finished 2 books. 3 more to reach 5."
    activity::Streak currentStreak, longestStreak;

    QString phrase(const QVector<activity::Milestone> &ladder) const;

    // The height a kind needs at a comfortable shape size: its band, its
    // rows of shapes and its line.
    int kindHeight(int kind, int width) const;

    void arrange();

    void paintEvent(QPaintEvent *event) override;
};
} // namespace kobalt
