#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"
#include "app/reader/activity/charts/book_chart.h"

namespace kobalt {
class ActivityBookPage final : public ActivityPage
{
    class SessionRow;
    class BookHeading;

public:
    explicit ActivityBookPage(QWidget *parent);

    void forget();

    void reset();

    void setBook(const QString &key, const ActivityRecords &records, const QDate &now,
                 const ActivityOpenBook &open);

    void setProgress(const ActivityOpenBook &open, const ActivityRecords &records);

    const QVector<ActivitySession> &bookSessions() const { return sessions; }

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    QString book;
    QDate today, finish;
    activity::BookTotal total;
    QVector<ActivitySession> sessions;
    QMap<QDate, qint64> days;
    ActivityOpenBook extras;
    BookHeading *heading;
    StatsCell *timeCell, *sessionsCell, *lastCell;
    ui::ListHeader *chartBand, *sessionsBand;
    activity_ui::BookChart *chart;
    ui::PagerBar *pager;
    QVector<SessionRow *> rows;
    int page = 0, rowsTop = 0, listWidth = 0;

    int perPage() const;

    void arrange();

    void paintEvent(QPaintEvent *event) override;

    void showSessions(int target);
};
} // namespace kobalt
