#include "activity_books.h"
#include "ui/controls/panel.h"
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_calendar.h"
#include "app/reader/activity/charts/week_bars.h"
#include "app/reader/activity/charts/hour_bars.h"
#include "app/reader/activity/charts/badges.h"
#include "app/reader/activity/charts/book_chart.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/activity_style.h"
#include "app/reader/activity/stats_cell.h"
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
#include "activity_page_layout.h"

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

class ActivityBooks::BookRow final : public ui::Button
{
public:
    explicit BookRow(QWidget *parent) : ui::Button(QString(), parent) { }

    static int preferredHeight()
    {
        const int caption = ui::interfaceLineHeight(ui::captionFont());
        return rowHeight(sizes::rowHeight,
                         ui::interfaceLineHeight(ui::interfaceFont(chrome::labelText)) + ui::px(6)
                                 + caption + ui::px(18) + caption);
    }

    // The cover's size in this row: the row's height less its padding, at a
    // book's proportions.
    static QSize coverSize()
    {
        const int height = preferredHeight() - 2 * ui::px(22);
        return { height * 2 / 3, height };
    }

    void setBook(const activity::BookTotal &value, const QString &caption = {})
    {
        book = value;
        copyCaption = caption;
        author = authorCaption(book.author);
        setAccessibleName(book.title);
        setAccessibleDescription(caption);
        update();
    }

    void setCover(const QImage &image, bool gone)
    {
        cover = image;
        missing = gone;
        update();
    }

    activity::BookTotal book;
    QString copyCaption;
    QDate month;
    QImage cover;
    bool missing = false;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        const auto note = ui::noteColor(this);
        painter.fillRect(rect(),
                         isDown() ? ui::themeColors(this).pressedPaper
                                  : palette().color(QPalette::Window));
        painter.fillRect(0, height() - ui::metrics::control::border, width(),
                         ui::metrics::control::border, ui::dividerColor(this));
        const int figureWidth =
                drawFigure(nullptr, 0, 0, book.milliseconds, sizes::figureText * 3 / 4, ink);
        const QFont caption(ui::captionFont());
        const auto sessions =
                plural("activity.session_count", "activity.sessions_count", book.sessions)
                        .toUpper();
        const int right = width() - chrome::inset;
        const int textRight = right - qMax(figureWidth, ui::interfaceTextWidth(sessions, caption))
                - chrome::inset;
        // The cover, or until it arrives or without one, a frame with the
        // title's first letter.
        const auto frame = coverSize();
        const QRect coverArea(chrome::inset, (height() - frame.height()) / 2, frame.width(),
                              frame.height());
        if (!cover.isNull()) {
            const auto shown = cover.size().scaled(frame, Qt::KeepAspectRatio);
            const QRect image(coverArea.left() + (frame.width() - shown.width()) / 2,
                              coverArea.top() + (frame.height() - shown.height()) / 2,
                              shown.width(), shown.height());
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(image, cover);
            ui::paintEdges(painter, image,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           palette().color(QPalette::Mid), 1);
        } else {
            painter.fillRect(coverArea, levelColor(this, 1));
            ui::paintEdges(painter, coverArea,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           palette().color(QPalette::Mid));
            if (missing) {
                // A book no longer on the device gets a plain cover: a title
                // block and an author line, without a letter.
                const int inset = frame.width() / 6, rule = qMax(2, frame.height() / 40);
                const int width = frame.width() - 2 * inset;
                const auto lines = levelColor(this, 3);
                painter.fillRect(coverArea.left() + inset, coverArea.top() + frame.height() / 5,
                                 width, rule, lines);
                painter.fillRect(coverArea.left() + inset,
                                 coverArea.top() + frame.height() / 5 + 3 * rule, width * 2 / 3,
                                 rule, lines);
                painter.fillRect(coverArea.left() + inset, coverArea.bottom() - frame.height() / 5,
                                 width / 2, rule, lines);
            } else {
                drawText(painter, coverArea, book.title.left(1).toUpper(), Qt::AlignCenter,
                         ui::brandFont(frame.width() * 3 / 5), note);
            }
        }
        const int left = coverArea.right() + 1 + ui::px(24);
        const QFont title(ui::interfaceFont(chrome::labelText));
        const int titleHeight = ui::interfaceLineHeight(title);
        const int captionHeight = ui::interfaceLineHeight(caption);
        const int block = titleHeight + ui::px(6) + captionHeight + ui::px(18) + captionHeight;
        int y = (height() - block) / 2;
        drawText(painter, QRect(left, y, textRight - left, titleHeight),
                 ui::elideInterfaceText(book.title, title, textRight - left),
                 Qt::AlignLeft | Qt::AlignTop, title, ink);
        y += titleHeight + ui::px(6);
        drawCaption(painter, QRect(left, y, textRight - left, captionHeight),
                    ui::elideInterfaceText(author, caption, textRight - left),
                    Qt::AlignLeft | Qt::AlignTop, note);
        y += captionHeight + ui::px(18);
        if (!copyCaption.isEmpty()) {
            drawCaption(painter, QRect(left, y, textRight - left, captionHeight),
                        ui::elideInterfaceText(copyCaption, caption, textRight - left),
                        Qt::AlignLeft | Qt::AlignTop, ink);
        } else if (book.finished) {
            drawCaption(painter, QRect(left, y, textRight - left, captionHeight),
                        strings::get("activity.finished_mark"), Qt::AlignLeft | Qt::AlignTop, ink);
        } else if (book.percent >= 0) {
            const int bar = qMin<int>(sizes::progressWidth, textRight - left - ui::px(100));
            const QRect track(left, y + (captionHeight - sizes::progressHeight) / 2, bar,
                              sizes::progressHeight);
            painter.fillRect(track.adjusted(0, 0, -(track.width() * (100 - book.percent) / 100), 0),
                             ink);
            ui::paintEdges(painter, track,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           ink);
            drawCaption(painter, QRect(left + bar + ui::px(16), y, ui::px(120), captionHeight),
                        strings::percentage(book.percent), Qt::AlignLeft | Qt::AlignTop, ink);
        }
        const int baseline = height() / 2 - ui::px(4);
        drawFigure(&painter, right, baseline, book.milliseconds, sizes::figureText * 3 / 4, ink);
        drawCaption(painter,
                    QRect(right - ui::px(400), baseline + ui::px(14), ui::px(400), captionHeight),
                    sessions, Qt::AlignRight | Qt::AlignTop, note);
    }

private:
    QString author;
};

ActivityBooks::ActivityBooks(QWidget *parent, const QString &name, const QString &row,
                             bool hiddenRow)
    : ActivityPage(parent), rowName(row)
{
    setObjectName(name);
    pager = new ui::PagerBar(this, name);
    pager->onTurn(this, [this](int direction) { showPage(pager->turnTarget(direction)); });
    empty = new ui::InterfaceLabel(strings::get("activity.no_books"), this);
    empty->setObjectName(name + "Empty");
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    ui::setTreeLook(empty, ui::looks::font(chrome::labelText).transparent());
    if (!hiddenRow)
        return;
    hiddenLink = new LinkRow(this, "activityHiddenBooks", strings::get("activity.hidden_books"));
    hiddenLink->hide();
    connect(hiddenLink, &QPushButton::clicked, this, [this] {
        if (hiddenRequested)
            hiddenRequested();
    });
}

void ActivityBooks::reset()
{
    months.clear();
    hiddenCount = page = 0;
    pages.clear();
    copyCaptions.clear();
    copyDescriptions.clear();
    clearCovers();
    for (auto *row : rows) {
        row->setBook({}, {});
        row->setCover({}, false);
        row->hide();
    }
    setProperty("activity_covers_pending", 0);
}

void ActivityBooks::setSummary(const activity::Summary &summary, const ActivityRecords &)
{
    setGroups(summary.months, int(summary.hiddenBooks.size()));
}

void ActivityBooks::setGroups(const QVector<activity::MonthBooks> &groups, int hidden,
                              bool firstPage)
{
    clearCovers();
    months = groups;
    hiddenCount = hidden;
    // A reload, such as after hiding a book, keeps the page in view.
    showPage(firstPage ? 0 : page);
}

void ActivityBooks::resizeEvent(QResizeEvent *)
{
    showPage(page);
}

void ActivityBooks::showEvent(QShowEvent *)
{
    showPage(page);
}

void ActivityBooks::paginate()
{
    pages.clear();
    const int header = ui::metrics::list::headerHeight;
    const int room = height() - chrome::actionHeight;
    const int row = BookRow::preferredHeight();
    QVector<Item> current;
    int used = 0;
    for (int month = 0; month < months.size(); ++month) {
        for (int book = 0; book < months[month].books.size(); ++book) {
            const bool needsBand = book == 0 || current.isEmpty();
            const int need = row + (needsBand ? header : 0);
            if (!current.isEmpty() && used + need > room) {
                pages.append(current);
                current.clear();
                used = 0;
            }
            if (book == 0 || current.isEmpty()) {
                current.append({ month, -1 });
                used += header;
            }
            current.append({ month, book });
            used += row;
        }
    }
    // The row to the hidden books ends the list.
    if (hiddenCount && hiddenLink) {
        if (!current.isEmpty() && used + chapters::activityHeight > room) {
            pages.append(current);
            current.clear();
        }
        current.append({ hiddenItem, hiddenItem });
    }
    if (!current.isEmpty())
        pages.append(current);
}

void ActivityBooks::showPage(int target)
{
    paginate();
    page = qBound(0, target, qMax(0, int(pages.size()) - 1));
    int bandsUsed = 0, rowsUsed = 0, y = 0;
    QVector<activity::BookTotal> wanted;
    if (hiddenLink)
        hiddenLink->hide();
    if (!pages.isEmpty())
        for (const auto &item : pages[page]) {
            if (item.month == hiddenItem) {
                hiddenLink->setCaption(QString::number(hiddenCount));
                hiddenLink->setGeometry(0, y, width(), chapters::activityHeight);
                hiddenLink->show();
                y += chapters::activityHeight;
                continue;
            }
            const auto &month = months[item.month];
            if (item.book < 0) {
                if (bandsUsed == bands.size())
                    bands.append(band("activityMonthBand"));
                auto *header = bands[bandsUsed++];
                setBand(header,
                        month.month.isValid()
                                ? english().toString(month.month, QStringLiteral("MMMM yyyy"))
                                : strings::get("activity.hidden"),
                        (showCopySource
                                 ? strings::get("activity.copies_count").arg(month.books.size())
                                 : plural("activity.book_count", "activity.books_count",
                                          month.books.size()))
                                + QStringLiteral(" · ") + duration(month.milliseconds));
                header->setGeometry(0, y, width(), ui::metrics::list::headerHeight);
                header->show();
                y += ui::metrics::list::headerHeight;
                continue;
            }
            if (rowsUsed == rows.size()) {
                auto *row = new BookRow(this);
                row->setObjectName(rowName + QString::number(rowsUsed + 1));
                connect(row, &QPushButton::clicked, this, [this, row] {
                    if (chosen)
                        chosen(row->month, row->book.book);
                });
                rows.append(row);
            }
            auto *row = rows[rowsUsed++];
            const auto &book = month.books[item.book];
            const int copies = month.copies.value(book.book).size();
            row->month = month.month;
            QString caption;
            if (copies)
                caption = strings::get("activity.copies_count").arg(copies);
            else if (showCopySource)
                caption = copyCaptions.value(book.book);
            row->setBook(book, caption);
            if (showCopySource)
                row->setAccessibleDescription(copyDescriptions.value(book.book));
            row->setCover(covers.value(month.books[item.book].book),
                          missingBooks.contains(month.books[item.book].book));
            if (!known.contains(month.books[item.book].book))
                wanted.append(month.books[item.book]);
            row->setGeometry(0, y, width(), BookRow::preferredHeight());
            row->show();
            y += BookRow::preferredHeight();
        }
    for (int index = bandsUsed; index < bands.size(); ++index)
        bands[index]->hide();
    for (int index = rowsUsed; index < rows.size(); ++index)
        rows[index]->hide();
    empty->setGeometry(chrome::inset, 0, width() - 2 * chrome::inset, height());
    empty->setVisible(pages.isEmpty());
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(page, qMax(1, int(pages.size())));
    // Only the shown rows ask for covers. A new request replaces an older
    // one that has not finished. Tests wait until the shown rows have theirs.
    setProperty("activity_covers_pending", int(wanted.size()));
    if (!wanted.isEmpty() && coversRequested && isVisible())
        coversRequested(wanted, BookRow::coverSize());
    prepareRows(this);
}

void ActivityBooks::setCover(const QString &book, const QImage &cover, bool missing)
{
    known.insert(book);
    covers.insert(book, cover);
    if (missing)
        missingBooks.insert(book);
    // Covers can arrive while another tab hides the page, so rows count as
    // shown when the page shows them.
    for (auto *row : rows)
        if (row->isVisibleTo(this) && row->book.book == book)
            row->setCover(cover, missing);
    int waiting = 0;
    for (auto *row : rows)
        waiting += row->isVisibleTo(this) && !known.contains(row->book.book);
    setProperty("activity_covers_pending", waiting);
}

void ActivityBooks::clearCovers()
{
    known.clear();
    missingBooks.clear();
    covers.clear();
}
} // namespace kobalt
