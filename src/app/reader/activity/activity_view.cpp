#include "ui/controls/panel.h"
#include "activity_view.h"
#include "activity_calendar.h"
#include "app/reader/activity/charts/week_bars.h"
#include "app/reader/activity/charts/hour_bars.h"
#include "app/reader/activity/charts/badges.h"
#include "app/reader/activity/charts/book_chart.h"
#include "activity_page.h"
#include "activity_style.h"
#include "stats_cell.h"
#include "platform/api/display_refresh.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QUrl>
#include <QDateTime>
#include <QLocale>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSet>
#include <algorithm>
#include "app/reader/activity/pages/activity_overview.h"
#include "app/reader/activity/pages/activity_books.h"
#include "app/reader/activity/pages/activity_records_page.h"
#include "app/reader/activity/pages/activity_milestones.h"
#include "app/reader/activity/pages/activity_book_page.h"
#include "app/reader/activity/pages/activity_page_layout.h"

namespace kobalt {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;
namespace sizes = ui::metrics::activity;

using activity_ui::Badges;
using activity_ui::BookChart;
using activity_ui::day;
using activity_ui::drawCaption;
using activity_ui::drawText;
using activity_ui::duration;
using activity_ui::english;
using activity_ui::hour;
using activity_ui::HourBars;
using activity_ui::levelColor;
using activity_ui::minute;
using activity_ui::plural;
using activity_ui::WeekBars;

using activity_ui::authorCaption;
using activity_ui::clock;
using activity_ui::drawFigure;
using activity_ui::prepareRows;
using activity_ui::rowHeight;

ActivityView::ActivityView(QWidget *parent, bool colorDisplay) : ui::Panel(parent)
{
    setObjectName("activity");
    header = new ui::Panel(this, Qt::BottomEdge);
    header->setObjectName("activityHeader");
    static_cast<ui::Panel *>(header)->setEdgeWidth(chrome::heavyRule);
    back = new ui::CellButton(ui::ControlIcon::Back, header);
    back->setObjectName("activityBack");
    back->setAccessibleName(strings::get("common.back"));
    back->setRule(Qt::RightEdge);
    back->hide();
    connect(back, &QPushButton::clicked, this, [this] {
        if (detail == Detail::Book) {
            closeBook(bookKey);
            return;
        }
        detail = Detail::None;
        arrange();
    });
    title = new ui::PageHeading(strings::get("activity.title"), header);
    title->setObjectName("activityTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    // A book's page can hide the book from the lists or delete its activity.
    hideCell = new ui::CellButton(ui::ControlIcon::Hidden, header);
    hideCell->setObjectName("activityHideBook");
    hideCell->setCheckable(true);
    hideCell->setRule(Qt::LeftEdge);
    hideCell->hide();
    connect(hideCell, &QPushButton::clicked, this, [this](bool hidden) {
        if (hideRequested)
            hideRequested(bookKey, hidden);
    });
    deleteCell = new ui::CellButton(ui::ControlIcon::Trash, header);
    deleteCell->setObjectName("activityDeleteBook");
    deleteCell->setAccessibleName(strings::get("activity.delete_book"));
    deleteCell->setToolTip(strings::get("activity.delete_book"));
    deleteCell->setRule(Qt::LeftEdge);
    deleteCell->hide();
    connect(deleteCell, &QPushButton::clicked, this, [this] {
        if (deleteRequested)
            deleteRequested(bookKey, activity::bookTotal(records, bookKey, summary.today).title);
    });
    close = new ui::CellButton(ui::ControlIcon::Close, header);
    close->setObjectName("activityClose");
    close->setAccessibleName(strings::get("activity.close"));
    close->setRule(Qt::LeftEdge);
    connect(close, &QPushButton::clicked, this, [this] {
        if (closed)
            closed();
    });
    message = new ui::InterfaceLabel(this);
    message->setObjectName("activityMessage");
    message->setAlignment(Qt::AlignCenter);
    message->setWordWrap(true);
    ui::setTreeLook(message, ui::looks::font(chrome::labelText).transparent());
    overview = new ActivityOverview(this);
    calendar = new ActivityCalendar(this, colorDisplay);
    books = new ActivityBooks(this, "activityBooks", "activityBook", true);
    books->chosen = [this](QDate month, const QString &key) {
        for (const auto &group : summary.months)
            if (group.month == month && group.copies.contains(key)) {
                const auto copy = group.copies.value(key).first();
                copiesTitle = copy.title.simplified();
                copiesAuthor = copy.author.simplified();
                copiesMonth = month;
                detail = Detail::Copies;
                updateCopies(true);
                arrange();
                return;
            }
        openBook(key);
    };
    books->coversRequested = [this](const QVector<activity::BookTotal> &wanted, QSize size) {
        if (coversRequested)
            coversRequested(wanted, size);
    };
    books->hiddenRequested = [this] {
        detail = Detail::Hidden;
        arrange();
    };
    hiddenPage = new ActivityBooks(this, "activityHidden", "activityHiddenBook", false);
    hiddenPage->chosen = [this](QDate, const QString &key) {
        openBook(key);
        bookReturn = Detail::Hidden;
    };
    hiddenPage->coversRequested = books->coversRequested;
    copiesPage = new ActivityBooks(this, "activityCopies", "activityCopy", false);
    copiesPage->showCopySource = true;
    copiesPage->chosen = [this](QDate, const QString &key) {
        openBook(key);
        bookReturn = Detail::Copies;
    };
    copiesPage->coversRequested = books->coversRequested;
    recordsPage = new ActivityRecordsPage(this);
    bookPage = new ActivityBookPage(this);
    milestonesPage = new ActivityMilestones(this);
    recordsPage->allRequested = [this] {
        detail = Detail::Milestones;
        arrange();
    };
    // The sections are cells in the top bar, as the Library's views are. The
    // reading menu keeps the bottom edge for its own tabs.
    const char *const names[] = { "Overview", "Calendar", "Books", "Records" };
    const char *const labels[] = { "activity.tab_overview", "activity.tab_calendar",
                                   "activity.tab_books", "activity.tab_records" };
    const ui::ControlIcon icons[] = { ui::ControlIcon::Graph, ui::ControlIcon::Calendar,
                                      ui::ControlIcon::Books, ui::ControlIcon::Crown };
    for (int index = 0; index < 4; ++index) {
        auto *tab = new ui::CellButton(icons[index], header);
        tab->setObjectName(QString("activity%1Tab").arg(names[index]));
        tab->setAccessibleName(strings::get(labels[index]));
        tab->setToolTip(strings::get(labels[index]));
        tab->setCheckable(true);
        tab->setRule(Qt::LeftEdge);
        connect(tab, &QPushButton::clicked, this, [this, index] { showSection(Section(index)); });
        tabs.append(tab);
    }
    setLoading();
}

void ActivityView::reset()
{
    records = {};
    summary = {};
    openBookData = {};
    bookKey.clear();
    currentBook.clear();
    copiesMonth = {};
    copiesTitle.clear();
    copiesAuthor.clear();
    current = Section::Overview;
    fullHistory = false;
    detail = bookReturn = Detail::None;
    calendar->reset();
    for (auto *list : { books, hiddenPage, copiesPage })
        list->reset();
    milestonesPage->resetPage();
    bookPage->reset();
    setLoading();
}

void ActivityView::setLoading()
{
    loading = true;
    unavailable = false;
    message->setText(strings::get("activity.loading"));
    arrange();
}

void ActivityView::setUnavailable()
{
    loading = false;
    unavailable = true;
    message->setText(strings::get("activity.unavailable"));
    arrange();
}

void ActivityView::updateCopies(bool firstPage)
{
    activity::MonthBooks copies;
    copies.month = copiesMonth;
    for (const auto &month : summary.months) {
        if (month.month != copiesMonth)
            continue;
        for (const auto &group : month.copies) {
            const auto &copy = group.first();
            if (copy.title.simplified() == copiesTitle
                && copy.author.simplified() == copiesAuthor) {
                copies.books = group;
                break;
            }
        }
        break;
    }
    if (copies.books.isEmpty()) {
        if (detail == Detail::Copies)
            detail = Detail::None;
        if (bookReturn == Detail::Copies)
            bookReturn = Detail::None;
        return;
    }
    QStringList sources;
    for (const auto &copy : copies.books) {
        const QUrl identity(copy.identity);
        sources.append(identity.isLocalFile()                   ? identity.toLocalFile()
                               : copy.sourceKey.startsWith('/') ? copy.sourceKey
                                                                : copy.identity);
        copies.milliseconds += copy.milliseconds;
    }
    // Start each narrow caption at the part of its source that distinguishes
    // this copy. In sorted order only the two neighbouring sources can share
    // a longer prefix. Keep the complete source in the accessible description.
    auto ordered = sources;
    ordered.removeDuplicates();
    ordered.sort();
    QHash<QString, QString> labels;
    for (int i = 0; i < ordered.size(); ++i) {
        const auto &source = ordered[i];
        int start = 0;
        for (int other : { i - 1, i + 1 }) {
            if (other < 0 || other >= ordered.size())
                continue;
            int common = 0;
            while (common < source.size() && common < ordered[other].size()
                   && source[common] == ordered[other][common])
                ++common;
            start = qMax(start, common);
        }
        // When the source is also a prefix of another, show its filename.
        if (ordered.size() == 1 || start == source.size())
            start = source.lastIndexOf('/') + 1;
        labels.insert(source, source.mid(start));
    }
    copiesPage->copyCaptions.clear();
    copiesPage->copyDescriptions.clear();
    for (int i = 0; i < copies.books.size(); ++i) {
        const auto &copy = copies.books[i];
        const auto date =
                english().toString(activity::localDate(copy.last), QStringLiteral("d MMM yyyy"));
        const auto number = QString::number(i + 1) + QStringLiteral(" · ");
        auto caption = labels.value(sources[i]);
        if (!caption.isEmpty())
            caption += QStringLiteral(" · ");
        copiesPage->copyCaptions.insert(copy.book, number + caption + date);
        copiesPage->copyDescriptions.insert(copy.book,
                                            number + sources[i] + QStringLiteral(" · ") + date);
    }
    copiesPage->setGroups({ copies }, 0, firstPage);
}

void ActivityView::setOverview(activity::Summary computed, bool empty)
{
    summary = std::move(computed);
    loading = unavailable = false;
    message->setText(empty ? strings::get("activity.empty") : QString());
    overview->setSummary(summary, {});
    arrange();
}

void ActivityView::setRecords(ActivityRecords value, activity::Summary computed)
{
    fullHistory = true;
    records = std::move(value);
    summary = std::move(computed);
    loading = unavailable = false;
    message->setText(summary.days.isEmpty() && records.sessions.isEmpty()
                             ? strings::get("activity.empty")
                             : QString());
    overview->setSummary(summary, records);
    calendar->setSummary(summary, records);
    books->setSummary(summary, records);
    if (detail == Detail::Copies || bookReturn == Detail::Copies)
        updateCopies();
    activity::MonthBooks hidden;
    hidden.books = summary.hiddenBooks;
    for (const auto &book : hidden.books)
        hidden.milliseconds += book.milliseconds;
    hiddenPage->setGroups(hidden.books.isEmpty() ? QVector<activity::MonthBooks>()
                                                 : QVector<activity::MonthBooks>{ hidden },
                          0);
    // The last hidden book shown again leaves an empty list behind.
    if (detail == Detail::Hidden && hidden.books.isEmpty())
        detail = Detail::None;
    if (bookReturn == Detail::Hidden && hidden.books.isEmpty())
        bookReturn = Detail::None;
    recordsPage->setSummary(summary, records);
    milestonesPage->setMilestones(summary.milestones, summary.current, summary.longest);
    if (detail == Detail::Book)
        bookPage->setBook(bookKey, records, summary.today, openBookData);
    arrange();
}

void ActivityView::setOpenBook(const ActivityOpenBook &book)
{
    openBookData = book;
    if (detail == Detail::Book && bookKey == book.book)
        bookPage->setBook(bookKey, records, summary.today, openBookData);
}

void ActivityView::setCurrentBook(const QString &book)
{
    currentBook = book;
    arrange();
}

void ActivityView::setCover(const QString &book, const QImage &cover, bool missing)
{
    books->setCover(book, cover, missing);
    hiddenPage->setCover(book, cover, missing);
    copiesPage->setCover(book, cover, missing);
}

void ActivityView::showSection(Section section)
{
    current = section;
    detail = Detail::None;
    if (!fullHistory && current != Section::Overview && fullHistoryRequested) {
        fullHistory = true;
        setLoading();
        fullHistoryRequested();
        return;
    }
    arrange();
}

void ActivityView::openBook(const QString &book)
{
    // A book opened from a list starts at its newest sessions; only a reload
    // keeps the page.
    bookPage->forget();
    bookKey = book;
    bookReturn = Detail::None;
    detail = Detail::Book;
    bookPage->setBook(bookKey, records, summary.today, openBookData);
    arrange();
    if (bookRequested)
        bookRequested(book);
}

void ActivityView::closeBook(const QString &book)
{
    if (detail != Detail::Book || book != bookKey)
        return;
    detail = bookReturn;
    bookReturn = Detail::None;
    arrange();
}

void ActivityView::resizeEvent(QResizeEvent *event)
{
    ui::Panel::resizeEvent(event);
    arrange();
}

void ActivityView::arrange()
{
    const int bar = chrome::actionHeight;
    const int cellHeight = bar - chrome::heavyRule;
    const bool sub = detail != Detail::None;
    header->setGeometry(0, 0, width(), bar);
    back->setVisible(sub);
    title->setText(detail == Detail::Book ? strings::get("activity.book_title")
                           : detail == Detail::Milestones
                           ? strings::get("activity.milestones_title")
                           : detail == Detail::Copies ? strings::get("activity.copies")
                           : detail == Detail::Hidden ? strings::get("activity.hidden_title")
                                                      : strings::get("activity.title"));
    // The section cells give way to the title on a narrow screen.
    const int titleWidth = ui::interfaceTextWidth(title->text(), ui::brandFont(chrome::titleText))
            + 2 * chrome::inset;
    const int cell = sub ? int(chrome::cellWidth)
                         : qBound(int(chrome::compactCellWidth), (width() - titleWidth) / 5,
                                  int(chrome::cellWidth));
    back->setGeometry(0, 0, cell, cellHeight);
    close->setGeometry(width() - cell, 0, cell, cellHeight);
    // A book's page puts its actions where the sections were.
    const bool ready = !loading && !unavailable && message->text().isEmpty();
    const bool book = detail == Detail::Book && ready;
    const bool hidden = records.hidden.contains(bookKey);
    hideCell->setVisible(book);
    hideCell->setChecked(hidden);
    const auto hideLabel = strings::get(hidden ? "activity.show_book" : "activity.hide_book");
    hideCell->setAccessibleName(hideLabel);
    hideCell->setToolTip(hideLabel);
    deleteCell->setVisible(book && bookKey != currentBook);
    const int actions = book ? 1 + int(deleteCell->isVisibleTo(header)) : 0;
    deleteCell->setGeometry(width() - 2 * cell, 0, cell, cellHeight);
    hideCell->setGeometry(width() - cell * (1 + actions), 0, cell, cellHeight);
    const int tabsLeft = width() - cell * (sub ? 1 + actions : 1 + int(tabs.size()));
    title->setGeometry(sub ? cell : 0, 0, tabsLeft - (sub ? cell : 0), cellHeight);
    for (int index = 0; index < tabs.size(); ++index) {
        tabs[index]->setGeometry(tabsLeft + index * cell, 0, cell, cellHeight);
        tabs[index]->setVisible(!sub);
        tabs[index]->setChecked(int(current) == index);
        tabs[index]->setEnabled(ready);
    }
    const QRect body(0, bar, width(), height() - bar);
    message->setGeometry(body.adjusted(chrome::inset, 0, -chrome::inset, 0));
    message->setVisible(!ready);
    const QVector<QWidget *> pages{ overview, calendar, books, recordsPage };
    for (int index = 0; index < pages.size(); ++index) {
        pages[index]->setVisible(ready && !sub && int(current) == index);
        pages[index]->setGeometry(body);
    }
    bookPage->setVisible(ready && detail == Detail::Book);
    bookPage->setGeometry(body);
    milestonesPage->setVisible(ready && detail == Detail::Milestones);
    milestonesPage->setGeometry(body);
    hiddenPage->setVisible(ready && detail == Detail::Hidden);
    hiddenPage->setGeometry(body);
    copiesPage->setVisible(ready && detail == Detail::Copies);
    copiesPage->setGeometry(body);
    update();
}
} // namespace kobalt
