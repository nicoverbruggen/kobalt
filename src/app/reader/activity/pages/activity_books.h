#pragma once
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/stats_cell.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/rows/list_header.h"
#include "activity_link_row.h"

namespace kobalt {
class ActivityBooks final : public ActivityPage
{
    class BookRow;

public:
    // `name` names the page and its pager; `row` names its book rows. The
    // hidden books' list has its own names and no row to itself.
    ActivityBooks(QWidget *parent, const QString &name, const QString &row, bool hiddenRow);

    void reset();

    void setSummary(const activity::Summary &summary, const ActivityRecords &) override;

    // The books in groups, each under its band, and a row to the hidden
    // books after them when there are any. A group without a month is the
    // hidden books' own list.
    void setGroups(const QVector<activity::MonthBooks> &groups, int hidden, bool firstPage = false);

    // A copy's number and source, the date that follows them, and the whole text.
    QHash<QString, QString> copyCaptions, copyDates, copyDescriptions;
    bool showCopySource = false;
    std::function<void(QDate, const QString &)> chosen;
    std::function<void()> hiddenRequested;

protected:
    void resizeEvent(QResizeEvent *) override;

    // Covers are asked for only while the page shows: the hidden books' list
    // and Books share one cover loader, whose newest request wins.
    void showEvent(QShowEvent *) override;

private:
    struct Item
    {
        int month = 0, book = -1;
    };

    QVector<activity::MonthBooks> months;
    QString rowName;
    int hiddenCount = 0;
    LinkRow *hiddenLink = nullptr;
    QVector<QVector<Item>> pages;
    QVector<ui::ListHeader *> bands;
    QVector<BookRow *> rows;
    ui::PagerBar *pager;
    QLabel *empty;
    int page = 0;

    // Fills pages top to bottom. A month's band starts each page it continues
    // on, and never ends a page alone.
    void paginate();

    static constexpr int hiddenItem = -2;

    void showPage(int target);

public:
    std::function<void(const QVector<activity::BookTotal> &, QSize)> coversRequested;

    void setCover(const QString &book, const QImage &cover, bool missing);

private:
    void clearCovers();

    QHash<QString, QImage> covers;
    QSet<QString> known, missingBooks;
};
} // namespace kobalt
