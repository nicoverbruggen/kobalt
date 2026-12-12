#include "library_view.h"
#include "about_screen.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/loading.h"
#include "ui/controls/options.h"
#include "ui/controls/paging.h"
#include "ui/controls/query_edit.h"
#include "ui/controls/rows.h"
#include "ui/dialogs/action_menu.h"
#include "ui/dialogs/modals.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "app/reader/panels/word_list.h"
#include "app/reader/panels/word_page.h"
#include "library/arrangement.h"
#include "library/book_metadata.h"
#include "publication/publication.h"
#include "storage/annotation_database.h"
#include "reading/features.h"
#include "reading/appearance_settings.h"
#include "storage/reader_storage.h"
#include "storage/saved_words.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "reading/reading_density.h"
#include "support/percentage_text.h"
#include "ui/input/hold_timer.h"
#include <QPointer>
#include <utility>
#include <QApplication>
#include <QCache>
#include <QFile>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScroller>
#include <QTimer>
#include <QVBoxLayout>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;
using ui::Px;
using ui::TextPx;

namespace metrics {
// Library sizes in pixels of a 300 ppi screen, like the reader's.
inline constexpr Px modeWidth{ 104 };
// The grid's cells hold a 2:3 cover and, for a book in progress, a bar under
// it. The cover itself names the book. Covers aim for these widths.
inline constexpr Px smallCover{ 200 }, mediumCover{ 260 }, largeCover{ 340 };
inline constexpr Px gridGap{ 28 }, gridTop{ 28 }, gridBarGap{ 10 };
// List rows use the reader's three-line height.
inline constexpr Px thumbWidth{ 120 }, thumbHeight{ 180 }, thumbPadding{ 20 }, progressWidth{ 150 },
        barWidth{ 88 }, barHeight{ 14 };
// Keep onboarding readable in a wide library and scrollable on short screens.
// Its text grows with large text; the buttons keep their height.
inline constexpr Px emptyMargin{ 54 }, emptyWidth{ 800 }, buttonHeight{ 108 };
inline constexpr TextPx message{ 56 }, body{ 30 };
// A held finger may drift this far, about 4 mm, before the hold becomes a drag.
inline constexpr Px holdSlop{ 48 };
inline constexpr int coverCacheEntries = 64, throttleMilliseconds = 1000;
} // namespace metrics

// The view behind each toolbar cell, in toolbar order.
constexpr View modeViews[] = { View::Home, View::List, View::Grid };

namespace {
class LibrarySearchEdit final : public QLineEdit
{
public:
    using QLineEdit::QLineEdit;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        // The canvas forwards taps as mouse events. Qt only assigns click
        // focus automatically for a spontaneous mouse press.
        setFocus(Qt::MouseFocusReason);
        QLineEdit::mousePressEvent(event);
    }
};

ui::Button *actionButton(QWidget *parent, const QString &text, const char *name, bool primary)
{
    auto *button = new ui::Button(text, parent);
    button->setObjectName(name);
    button->setProperty("reader_primary_action", primary);
    ui::setLook(button,
                (primary ? ui::looks::primary() : ui::looks::outlined()).size(chrome::labelText));
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    button->setFocusPolicy(Qt::StrongFocus);
    return button;
}

QSize listCells(QSize screen, int availableHeight)
{
    if (screen.width() > screen.height() && isPhoneScreen(screen, ui::density())) {
        // Size compact rows for the three text lines, then fit the cover to the row.
        return { 2, qBound(1, availableHeight / int(ui::metrics::list::threeLines), 2) };
    }
    const int rowHeight = qMax<int>(ui::metrics::list::threeLines,
                                    metrics::thumbHeight + 2 * metrics::thumbPadding);
    return { 1, qMax(1, availableHeight / rowHeight) };
}

QString countText(int count)
{
    return count == 1 ? strings::get("library.count_one")
                      : strings::get("library.count").arg(count);
}

QString statusText(const Book &book)
{
    switch (book.status()) {
    case Status::Finished:
        return strings::get("library.status_done");
    case Status::Reading:
        return strings::percentage(book.percent);
    case Status::New:
        break;
    }
    return strings::get("library.status_new");
}

QString seriesText(const Book &book)
{
    if (book.series.isEmpty())
        return {};
    return book.seriesIndex > 0 ? strings::get("library.series_number")
                                          .arg(book.series, QLocale().toString(book.seriesIndex))
                                : book.series;
}

// Plain caption text as the reader's list headers draw it.
void drawCaption(QPainter &painter, const QRect &rect, const QString &text, Qt::Alignment alignment,
                 const QColor &color, int pixels = chrome::captionText)
{
    auto font = ui::captionFont(pixels);
    painter.setFont(font);
    painter.setPen(color);
    ui::drawInterfaceText(painter, rect,
                          ui::elideInterfaceText(text.toUpper(), painter.font(), rect.width()),
                          alignment | Qt::AlignVCenter);
}

} // namespace

// The covers on screen, drawn as one widget so a page change repaints once.
class BookPages final : public QWidget
{
    friend class LibraryView;

public:
    BookPages(std::function<QString(const QString &)> coverPath, QWidget *parent)
        : QWidget(parent), coverPath(std::move(coverPath))
    {
        setObjectName("libraryPages");
        setProperty("reader_owns_swipes", true);
        setAttribute(Qt::WA_OpaquePaintEvent);
        covers.setMaxCost(metrics::coverCacheEntries);
        hold.setSingleShot(true);
        hold.setInterval(ui::metrics::input::longPressMilliseconds);
        connect(&hold, &QTimer::timeout, this, [this] { triggerHold(); });
    }

    struct Placement
    {
        QRect area, cover;
        Book book;
    };

    View view = View::Grid;
    CoverSize coverSize = CoverSize::Medium;
    QVector<Book> books;
    int page = 0;
    std::function<void(const QString &)> openRequested, holdRequested;
    std::function<void(int)> turnRequested;

    int pageCount()
    {
        layout();
        return qMax(1, pages);
    }

    QVector<Placement> placements()
    {
        layout();
        QVector<Placement> result;
        if (view == View::List) {
            const int first = page * perPage;
            for (int i = 0; i < perPage && first + i < books.size(); ++i) {
                const int column = i % columns, row = i / columns;
                const int left = column * width() / columns;
                const int right = (column + 1) * width() / columns;
                const int top = rowTop(row);
                const QRect area(left, top, right - left, rowTop(row + 1) - top);
                const int coverHeight = columns == 1
                        ? int(metrics::thumbHeight)
                        : qBound(1, area.height() - 2 * metrics::thumbPadding,
                                 int(metrics::thumbHeight));
                const QRect cover(left + chrome::inset, area.center().y() - coverHeight / 2,
                                  columns == 1 ? int(metrics::thumbWidth) : coverHeight * 2 / 3,
                                  coverHeight);
                result.append({ area, cover, books[first + i] });
            }
        } else {
            const int first = page * perPage;
            for (int i = 0; i < perPage && first + i < books.size(); ++i) {
                const int column = i % columns, row = i / columns;
                const QRect area(chrome::inset + column * (cellWidth + metrics::gridGap),
                                 rowTop(row), cellWidth, cellHeight);
                // A cover narrower than its column stands in the middle of it.
                const QRect cover(area.left() + (cellWidth - coverWidth) / 2, area.top(),
                                  coverWidth, coverWidth * 3 / 2);
                result.append({ area, cover, books[first + i] });
            }
        }
        return result;
    }

    QString emptyText;
    // Home starts its covers at the top and shows each book's percentage.
    bool home = false;

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::TouchCancel) {
            hold.stop();
            gestureActive = held = false;
            pressed.clear();
            setHighlight({});
            event->accept();
            return true;
        }
        return QWidget::event(event);
    }

    void resizeEvent(QResizeEvent *) override { dirty = true; }

    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        const auto paper = palette().color(QPalette::Window),
                   ink = palette().color(QPalette::WindowText);
        painter.fillRect(event->rect(), paper);
        DiagnosticOperation timing("library-page-paint");
        placed = placements();
        if (placed.isEmpty() && !emptyText.isEmpty()) {
            painter.setFont(ui::interfaceFont(chrome::labelText));
            painter.setPen(ui::noteColor(this));
            ui::drawWrappedInterfaceText(
                    painter, rect().adjusted(chrome::inset, 0, -chrome::inset, -height() / 3),
                    emptyText, Qt::AlignCenter);
            return;
        }
        if (view == View::List)
            paintList(painter, ink);
        else
            paintGrid(painter, ink, paper);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        gestureActive = true;
        // The books can change between a paint and the next press.
        placed = placements();
        held = false;
        start = event->pos();
        const auto hit = hitAt(start);
        pressed = hit >= 0 ? placed[hit].book.key : QString();
        if (!pressed.isEmpty())
            hold.start(event);
        setHighlight(pressed);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        // These pixels are the reader's 300 PPI pixels, so the system drag
        // distance, in screen points, would cancel a hold on the slightest drift.
        if ((event->pos() - start).manhattanLength() > metrics::holdSlop) {
            hold.stop();
            setHighlight({});
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (!std::exchange(gestureActive, false))
            return;
        if ((event->pos() - start).manhattanLength() > metrics::holdSlop)
            hold.stop();
        QPointer<BookPages> guard(this);
        if (hold.finish(event))
            triggerHold();
        if (!guard)
            return;
        setHighlight({});
        const auto key = std::exchange(pressed, {});
        if (std::exchange(held, false))
            return;
        const auto delta = event->pos() - start;
        // A horizontal swipe turns the page, as in the reader.
        if (qAbs(delta.x()) > 4 * QApplication::startDragDistance()
            && qAbs(delta.x()) > 2 * qAbs(delta.y())) {
            if (turnRequested)
                turnRequested(delta.x() < 0 ? 1 : -1);
            return;
        }
        placed = placements();
        const int released = hitAt(event->pos());
        if (!key.isEmpty() && released >= 0 && placed[released].book.key == key && openRequested)
            openRequested(key);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        placed = placements();
        const int hit = hitAt(event->pos());
        if (hit >= 0 && holdRequested) {
            held = true;
            hold.stop();
            setHighlight({});
            const auto key = placed[hit].book.key;
            holdRequested(key);
        }
    }

private:
    void triggerHold()
    {
        if (held || pressed.isEmpty())
            return;
        placed = placements();
        const auto hit = hitAt(start);
        if (hit < 0 || placed[hit].book.key != pressed)
            return;
        held = true;
        setHighlight({});
        if (holdRequested) {
            const auto key = pressed;
            holdRequested(key);
        }
    }

    // The book under a press, drawn pressed until the press ends or moves away.
    QString highlighted;

    void setHighlight(const QString &key)
    {
        if (highlighted == key)
            return;
        highlighted = key;
        update();
    }

    bool isHighlighted(const Placement &hit) const { return hit.book.key == highlighted; }

    std::function<QString(const QString &)> coverPath;
    QCache<QString, QImage> covers;
    QVector<Placement> placed;
    ui::HoldTimer hold;
    bool gestureActive = false;
    QPoint start;
    QSize laidOut;
    int perPage = 1, pages = 1, columns = 1, cellWidth = 0, cellHeight = 0, coverWidth = 0;
    QString pressed;
    // Rows on a page: the first row's top and the distance between rows.
    // Space a page cannot use is shared above, between and below the rows,
    // so a page looks the same on every screen size.
    int firstTop = 0, rowStep = 0;
    bool held = false;

public:
    bool dirty = true;

private:
    int rowTop(int row) const
    {
        // Round boundaries, not individual heights, so every list pixel belongs
        // to a row and the final row ends exactly at the pager.
        return view == View::List ? int(qint64(row) * height() / (perPage / columns))
                                  : firstTop + row * rowStep;
    }

    // Shares the space left under `rows` rows of `height`, with `gap` between
    // them, equally above, between and below the rows.
    void spread(int rows, int height, int gap)
    {
        const int spare = qMax(0, this->height() - rows * height - (rows - 1) * gap) / (rows + 1);
        firstTop = spare;
        rowStep = height + gap + spare;
    }

    static QString coverKey(const Book &book)
    {
        // Older catalogues reused cover file names when a book changed.
        return book.cover + QLatin1Char(':') + QString::number(book.modified);
    }

    const QImage *cover(const Book &book)
    {
        if (book.cover.isEmpty())
            return nullptr;
        const auto key = coverKey(book);
        if (auto *image = covers.object(key))
            return image->isNull() ? nullptr : image;
        // Missing or damaged files are cached as null images, so they are
        // not read again for every paint.
        DiagnosticOperation timing("library-cover-read-decode");
        QImageReader reader(coverPath(book.cover));
        const auto size = reader.size();
        auto *image = new QImage(size.isValid() && size.width() <= 1024 && size.height() <= 1024
                                         ? reader.read()
                                         : QImage());
        covers.insert(key, image);
        return image->isNull() ? nullptr : image;
    }

    void layout()
    {
        if (!dirty && laidOut == size())
            return;
        dirty = false;
        laidOut = size();
        const int available = height();
        if (view == View::List) {
            const auto cells = listCells(parentWidget()->size(), available);
            columns = cells.width();
            perPage = columns * cells.height();
            pages = (books.size() + perPage - 1) / perPage;
        } else {
            const int room = width() - 2 * chrome::inset, height = available - metrics::gridTop;
            const int target = coverSize == CoverSize::Small ? int(metrics::smallCover)
                    : coverSize == CoverSize::Medium         ? int(metrics::mediumCover)
                                                             : int(metrics::largeCover);
            int below = metrics::gridBarGap + metrics::barHeight;
            if (home)
                below += metrics::gridBarGap + percentHeight();
            // The nearest whole number of columns and rows for the target
            // size; covers then shrink to fit both ways, so a page is full.
            columns = qMax(2, qRound(qreal(room + metrics::gridGap) / (target + metrics::gridGap)));
            const int gridRows = qMax(1,
                                      qRound(qreal(height + metrics::gridGap)
                                             / (target * 3 / 2 + below + metrics::gridGap)));
            cellWidth = (room - (columns - 1) * metrics::gridGap) / columns;
            const int tallest = (height - (gridRows - 1) * metrics::gridGap) / gridRows - below;
            coverWidth = qMax(1, qMin(cellWidth, tallest * 2 / 3));
            cellHeight = coverWidth * 3 / 2 + below;
            perPage = columns * gridRows;
            if (home) {
                firstTop = metrics::gridTop;
                rowStep = cellHeight + metrics::gridGap;
            } else {
                spread(gridRows, cellHeight, metrics::gridGap);
            }
            pages = (books.size() + perPage - 1) / perPage;
        }
        page = qBound(0, page, qMax(0, pages - 1));
    }

    int hitAt(QPoint point) const
    {
        for (int i = 0; i < placed.size(); ++i)
            if (placed[i].area.contains(point))
                return i;
        return -1;
    }

    // A missing cover: the reopen card's drawing, a rule above and below the title.
    static void paintPlainCover(QPainter &painter, const QRect &rect, const Book &book,
                                const QColor &ink, const QColor &paper)
    {
        painter.fillRect(rect, paper);
        ui::paintEdges(painter, rect,
                       ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge, ink,
                       qMax(1, ui::px(2)));
        const int inset = qMax(4, rect.width() / 12);
        const int top = rect.top() + rect.height() / 3, bottom = rect.bottom() - rect.height() / 5;
        painter.fillRect(rect.left() + inset, top, rect.width() - 2 * inset, qMax(1, ui::px(2)),
                         ink);
        painter.fillRect(rect.left() + inset, bottom, rect.width() - 2 * inset, qMax(1, ui::px(2)),
                         ink);
        painter.setPen(ink);
        painter.setFont(ui::brandFont(qMax(8, rect.width() / 7)));
        ui::drawWrappedInterfaceText(painter,
                                     QRect(rect.left() + inset, top + inset / 2,
                                           rect.width() - 2 * inset, bottom - top - inset),
                                     book.displayTitle(), Qt::AlignLeft | Qt::AlignTop);
    }

    void paintCover(QPainter &painter, const QRect &box, const Book &book, const QColor &ink,
                    const QColor &paper, bool fit)
    {
        const auto *image = cover(book);
        if (!image) {
            paintPlainCover(painter, box, book, ink, paper);
            return;
        }
        QRect target = box;
        if (fit) {
            // Fit inside the cell's 2:3 box, standing on its bottom edge.
            const auto size = image->size().scaled(box.size(), Qt::KeepAspectRatio);
            target = QRect(box.left() + (box.width() - size.width()) / 2,
                           box.bottom() + 1 - size.height(), size.width(), size.height());
        }
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, *image);
        painter.restore();
    }

    void paintList(QPainter &painter, const QColor &ink)
    {
        const auto note = ui::noteColor(this), divider = ui::dividerColor(this);
        const auto paper = palette().color(QPalette::Window);
        for (const auto &hit : placed) {
            const auto &book = hit.book;
            const auto &area = hit.area;
            // A pressed row turns the reader's pressed gray, as list rows do.
            if (isHighlighted(hit))
                painter.fillRect(area, palette().color(QPalette::Midlight));
            if (area.left() > 0)
                painter.fillRect(area.left(), area.top(), qMax(1, ui::px(2)), area.height(),
                                 divider);
            paintCover(painter, hit.cover, book, ink, paper, true);
            const int left = hit.cover.right() + 1 + chrome::inset,
                      right = area.right() - metrics::progressWidth;
            const int textWidth = qMax(1, right - left);
            auto title = ui::interfaceFont(chrome::labelText);
            auto author = ui::interfaceFont(chrome::descriptionText);
            auto caption = ui::captionFont();
            const int titleHeight = ui::interfaceLineHeight(title),
                      authorHeight = ui::interfaceLineHeight(author),
                      captionHeight = ui::interfaceLineHeight(caption);
            const int gap = ui::px(6);
            // Center the lines the row has: title, then author and caption when present.
            const auto caption_ = seriesText(book);
            const int linesHeight = titleHeight + (book.author.isEmpty() ? 0 : gap + authorHeight)
                    + (caption_.isEmpty() ? 0 : gap + captionHeight);
            int y = area.center().y() - linesHeight / 2;
            painter.setFont(title);
            painter.setPen(ink);
            ui::drawInterfaceText(
                    painter, QRect(left, y, textWidth, titleHeight),
                    ui::elideInterfaceText(book.displayTitle(), painter.font(), textWidth),
                    Qt::AlignLeft | Qt::AlignVCenter);
            y += titleHeight + gap;
            if (!book.author.isEmpty()) {
                painter.setFont(author);
                painter.setPen(note);
                ui::drawInterfaceText(
                        painter, QRect(left, y, textWidth, authorHeight),
                        ui::elideInterfaceText(book.author, painter.font(), textWidth),
                        Qt::AlignLeft | Qt::AlignVCenter);
                y += authorHeight + gap;
            }
            if (!caption_.isEmpty())
                drawCaption(painter, QRect(left, y, textWidth, captionHeight), caption_,
                            Qt::AlignLeft, ink);
            // Progress column: the percentage over a bar, or New or Done.
            const QRect column(area.right() - metrics::progressWidth, area.top(),
                               metrics::progressWidth - chrome::inset, area.height());
            const bool reading = book.status() == Status::Reading;
            drawCaption(painter, column.adjusted(0, 0, 0, reading ? -metrics::barHeight - gap : 0),
                        statusText(book), Qt::AlignRight, ink, chrome::numberText);
            if (reading) {
                const QRect bar(column.right() + 1 - metrics::barWidth,
                                column.center().y() + captionHeight / 2, metrics::barWidth,
                                metrics::barHeight);
                ui::paintEdges(painter, bar,
                               ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge
                                       | Qt::BottomEdge,
                               ink, qMax(1, ui::px(2)));
                painter.fillRect(QRect(bar.left(), bar.top(), bar.width() * book.percent / 100,
                                       bar.height()),
                                 ink);
            }
            painter.fillRect(area.left(), area.bottom() + 1 - qMax(1, ui::px(2)), area.width(),
                             qMax(1, ui::px(2)), divider);
        }
    }

    void paintGrid(QPainter &painter, const QColor &ink, const QColor &paper)
    {
        for (const auto &hit : placed) {
            const auto &book = hit.book;
            paintCover(painter, hit.cover, book, ink, paper, true);
            // A pressed cover gets a heavy frame along its own edge, clear of the
            // progress bar and the neighbouring covers.
            if (isHighlighted(hit))
                ui::paintEdges(painter, hit.cover,
                               ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge
                                       | Qt::BottomEdge,
                               ink, ui::px(8));
            // A book in progress shows the list's outlined bar, without a number.
            if (book.status() == Status::Reading) {
                const QRect bar(hit.cover.left(), hit.cover.bottom() + 1 + metrics::gridBarGap,
                                hit.cover.width(), metrics::barHeight);
                ui::paintEdges(painter, bar,
                               ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge
                                       | Qt::BottomEdge,
                               ink, qMax(1, ui::px(2)));
                painter.fillRect(QRect(bar.left(), bar.top(), bar.width() * book.percent / 100,
                                       bar.height()),
                                 ink);
                // On its own line, the percentage always has the cover's width.
                if (home)
                    drawCaption(painter,
                                QRect(bar.left(), bar.bottom() + 1 + metrics::gridBarGap,
                                      bar.width(), percentHeight()),
                                strings::percentage(book.percent), Qt::AlignLeft, ink,
                                chrome::numberText);
            }
        }
    }

    static int percentHeight()
    {
        return ui::interfaceLineHeight(ui::captionFont(chrome::numberText));
    }
};

// Sort and filter choices, dropped over the top of the books. A short screen
// puts each group in its own column, side by side.
class SortSheet final : public ui::Panel
{
public:
    explicit SortSheet(QWidget *parent) : ui::Panel(parent)
    {
        setObjectName("librarySortSheet");
        auto *rows = new QHBoxLayout(this);
        rows->setContentsMargins(0, 0, 0, chrome::heavyRule);
        rows->setSpacing(0);
        for (int index = 0; index < 3; ++index) {
            columns[index] = new ui::Panel(this, index ? ui::Edges(Qt::LeftEdge) : ui::Edges());
            columnRows[index] = new QVBoxLayout(columns[index]);
            columnRows[index]->setContentsMargins(index ? int(ui::metrics::control::border) : 0, 0,
                                                  0, 0);
            columnRows[index]->setSpacing(0);
            rows->addWidget(columns[index], 1);
        }
        auto *sortHeading = new ui::ListHeader(this);
        sortHeading->setShaded(true);
        sortHeading->setCaptions(strings::get("library.sort_heading"));
        sorts = new ui::RadioList(this);
        sorts->setObjectName("librarySortChoices");
        sorts->add("librarySortOpened", strings::get("library.sort_opened"));
        sorts->add("librarySortAdded", strings::get("library.sort_added"));
        sorts->add("librarySortTitle", strings::get("library.sort_title"));
        sorts->add("librarySortAuthor", strings::get("library.sort_author"));
        sorts->add("librarySortSeries", strings::get("library.sort_series"));
        auto *showHeading = new ui::ListHeader(this);
        showHeading->setShaded(true);
        showHeading->setCaptions(strings::get("library.show_heading"));
        filters = new ui::RadioList(this);
        filters->setObjectName("libraryFilterChoices");
        filters->add("libraryShowAll", strings::get("library.show_all"));
        filters->add("libraryHideFinished", strings::get("library.hide_finished"));
        coverHeading = new ui::ListHeader(this);
        coverHeading->setShaded(true);
        coverHeading->setCaptions(strings::get("library.cover_heading"));
        covers = new ui::RadioList(this);
        covers->setObjectName("libraryCoverChoices");
        covers->add("libraryCoverSmall", strings::get("library.cover_small"));
        covers->add("libraryCoverMedium", strings::get("library.cover_medium"));
        covers->add("libraryCoverLarge", strings::get("library.cover_large"));
        groups = { sortHeading, sorts, showHeading, filters, coverHeading, covers };
        arrange(false, true);
    }

    // Cover size applies only to the cover grid.
    void arrange(bool sideBySide, bool grid)
    {
        coverHeading->setVisible(grid);
        covers->setVisible(grid);
        for (int index = 0; index < groups.size(); ++index) {
            const int column = sideBySide ? index / 2 : 0;
            for (auto *layout : columnRows)
                layout->removeWidget(groups[index]);
            columnRows[column]->addWidget(groups[index]);
        }
        // A shorter column keeps its rows at the top.
        for (auto *layout : columnRows) {
            for (int index = layout->count() - 1; index >= 0; --index)
                if (layout->itemAt(index)->spacerItem())
                    delete layout->takeAt(index);
            layout->addStretch(1);
        }
        columns[1]->setVisible(sideBySide);
        columns[2]->setVisible(sideBySide && grid);
    }

    ui::RadioList *sorts, *filters, *covers;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ui::Panel::paintEvent(event);
        QPainter painter(this);
        painter.fillRect(0, height() - chrome::heavyRule, width(), chrome::heavyRule,
                         palette().color(QPalette::WindowText));
    }

private:
    ui::Panel *columns[3];
    QVBoxLayout *columnRows[3];
    ui::ListHeader *coverHeading;
    QVector<QWidget *> groups;
};

// The folders the library scans, with the controls to add, remove and rescan.
class FolderPage final : public ui::Panel
{
public:
    FolderPage(const Index &index, QWidget *parent) : ui::Panel(parent), index(index)
    {
        setObjectName("libraryFolders");
        back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
        back->setObjectName("libraryFoldersBack");
        back->setRule(Qt::RightEdge);
        back->setAccessibleName(strings::get("library.back"));
        title = new kobalt::ui::InterfaceLabel(strings::get("library.folders"), this);
        title->setTextFormat(Qt::PlainText);
        ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
        heading = new ui::ListHeader(this);
        heading->setTrailingInset(chrome::cellWidth);
        viewport = new QWidget(this);
        content = new QWidget(viewport);
        pager = new ui::PagerBar(this, "libraryFolders");
        pager->onTurn(this, [this](int direction) {
            page = pager->turnTarget(direction);
            arrange();
        });
        check = new ui::DescribedOption(strings::get("library.check_at_start"),
                                        strings::get("library.check_at_start_description"),
                                        content);
        check->setObjectName("libraryCheckAtStart");
        auto look = check->presentation();
        look.indicator = ui::DescribedOption::Indicator::Square;
        look.dividers = Qt::BottomEdge;
        look.horizontalInset = chrome::inset;
        look.labelPixels = chrome::labelText;
        look.descriptionPixels = chrome::descriptionText;
        look.indicatorSize = { chrome::checkSize, chrome::checkSize };
        look.minimumRowHeight = chrome::optionHeight;
        check->setPresentation(look);
        add = actionButton(content, strings::get("library.add_folder"), "libraryFoldersAdd", true);
        rescan = actionButton(content, strings::get("library.rescan"), "libraryFoldersRescan",
                              false);
        description = new kobalt::ui::InterfaceLabel(strings::get("library.folders_description"),
                                                     content);
        description->setWordWrap(true);
        description->setTextFormat(Qt::PlainText);
        ui::setTreeLook(description,
                        ui::looks::font(chrome::descriptionText).captionInk().transparent());
        hide();
    }

    ui::CellButton *back;
    ui::DescribedOption *check;
    QPushButton *add, *rescan;
    std::function<void(const QString &)> removeRequested;

    void refresh()
    {
        heading->setCaptions(strings::get("library.folders_summary").arg(index.folders.size()),
                             strings::get("library.books_heading"));
        while (rows.size() < index.folders.size()) {
            auto *row = new ui::ListRow(content);
            auto *remove = row->addAction({}, strings::get("library.remove_folder"));
            const int position = rows.size();
            connect(remove, &QPushButton::clicked, this, [this, position] {
                if (position < index.folders.size() && removeRequested)
                    removeRequested(index.folders[position].key);
            });
            row->setEnabled(true);
            row->setObjectName(QString("libraryFolder%1").arg(position));
            remove->setObjectName(QString("libraryFolderRemove%1").arg(position));
            rows.append(row);
        }
        for (int i = 0; i < rows.size(); ++i) {
            if (i >= index.folders.size()) {
                rows[i]->hide();
                continue;
            }
            rows[i]->setTitle(index.folders[i].label);
            rows[i]->setDetail(index.folders[i].key.startsWith('/') ? index.folders[i].key
                                                                    : QString());
            rows[i]->setAccessory(ui::ListRow::Caption{
                    QString::number(index.folderBooks(index.folders[i].key)) });
        }
        check->setChecked(index.settings.checkAtStart);
        arrange();
    }

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }

    void paintEvent(QPaintEvent *event) override
    {
        ui::Panel::paintEvent(event);
        QPainter painter(this);
        painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                         palette().color(QPalette::WindowText));
    }

private:
    const Index &index;
    QLabel *title, *description;
    ui::ListHeader *heading;
    QVector<ui::ListRow *> rows;
    QWidget *viewport, *content;
    ui::PagerBar *pager;
    int page = 0;

    void arrange()
    {
        const int bar = chrome::actionHeight - chrome::heavyRule;
        back->setGeometry(0, 0, chrome::cellWidth, bar);
        title->setGeometry(chrome::cellWidth + chrome::inset, 0,
                           qMax(1, width() - chrome::cellWidth - 2 * chrome::inset), bar);
        heading->setGeometry(0, chrome::actionHeight, width(), ui::metrics::list::headerHeight);
        const int top = chrome::actionHeight + ui::metrics::list::headerHeight;
        int y = 0;
        QVector<QPair<int, int>> items;
        for (int i = 0; i < rows.size() && i < index.folders.size(); ++i) {
            rows[i]->setGeometry(0, y, width(), ui::metrics::list::twoLines);
            rows[i]->show();
            items.append({ y, y + int(ui::metrics::list::twoLines) });
            y += ui::metrics::list::twoLines;
        }
        const int checkHeight = check->heightForWidth(width());
        check->setGeometry(0, y, width(), checkHeight);
        items.append({ y, y + checkHeight });
        y += checkHeight + ui::metrics::spacing::gutter;
        const int buttons = width() - 2 * chrome::inset, buttonHeight = add->sizeHint().height();
        add->setGeometry(chrome::inset, y, buttons, buttonHeight);
        items.append({ y, y + buttonHeight });
        y += buttonHeight + ui::metrics::spacing::row;
        rescan->setGeometry(chrome::inset, y, buttons, buttonHeight);
        items.append({ y, y + buttonHeight });
        y += buttonHeight + ui::metrics::spacing::gutter;
        const int descriptionHeight = description->heightForWidth(buttons);
        description->setGeometry(chrome::inset, y, buttons, descriptionHeight);
        items.append({ y, y + descriptionHeight });
        const int bodyHeight = y + descriptionHeight;
        const bool overflow = bodyHeight > height() - top;
        const int available = qMax(1, height() - top - (overflow ? int(chrome::actionHeight) : 0));
        QVector<int> starts{ 0 };
        int start = 0;
        for (const auto &item : items) {
            if (item.second - start > available && item.first > start) {
                starts.append(item.first);
                start = item.first;
            }
            while (item.second - start > available) {
                start += available;
                starts.append(start);
            }
        }
        page = qBound(0, page, int(starts.size()) - 1);
        const int end = page + 1 < starts.size() ? starts[page + 1] : bodyHeight;
        const int used = qMin(available, qMax(0, end - starts[page]));
        viewport->setGeometry(0, top, width(), used);
        content->setGeometry(0, -starts[page], width(), bodyHeight);
        pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
        pager->setPage(page, starts.size(), {}, true);
        pager->setBlankArea({ chrome::inset, top + used, qMax(1, width() - 2 * int(chrome::inset)),
                              available - used });
    }
};

LibraryView::LibraryView(const Index &index, std::function<QString(const QString &)> coverPath,
                         QWidget *parent, QString fixedBookFolder)
    : ui::Panel(parent),
      index(index),
      fixedBookFolder(std::move(fixedBookFolder)),
      coverPath(coverPath)
{
    setObjectName("library");
    setAttribute(Qt::WA_StyledBackground);
    ui::styleRoot(this);
    const auto cell = [this](ui::ControlIcon icon, const char *name, const QString &label) {
        auto *button = new ui::CellButton(icon, this);
        button->setObjectName(name);
        button->setProperty("themed_icon", true);
        button->setAccessibleName(label);
        button->setRule(Qt::LeftEdge);
        return button;
    };
    search = cell(ui::ControlIcon::Search, "librarySearch", strings::get("library.search"));
    more = cell(ui::ControlIcon::More, "libraryMore", strings::get("library.more"));
    closeSearch = cell(ui::ControlIcon::Close, "libraryCloseSearch",
                       strings::get("library.close_search"));
    closeSearch->hide();
    query = new LibrarySearchEdit(this);
    kobalt::ui::prepareNativeEditor(query);
    query->setObjectName("librarySearchQuery");
    query->setMaxLength(128);
    query->setPlaceholderText(strings::get("library.search_placeholder"));
    query->setInputMethodHints(Qt::ImhNoPredictiveText);
    ui::setLook(query,
                ui::looks::font(chrome::queryText).unedged().padded(0).filled(ui::Tone::Paper));
    query->hide();
    // Home first, then the views that list every book.
    const char *modeNames[] = { "libraryViewHome", "libraryViewList", "libraryViewGrid" };
    const char *modeLabels[] = { "library.view_home", "library.view_list", "library.view_grid" };
    const ui::ControlIcon modeIcons[] = { ui::ControlIcon::Home, ui::ControlIcon::Rows,
                                          ui::ControlIcon::Grid };
    for (int i = 0; i < 3; ++i) {
        auto *mode = cell(modeIcons[i], modeNames[i], strings::get(modeLabels[i]));
        mode->setCheckable(true);
        modes.append(mode);
        connect(mode, &QPushButton::clicked, this, [this, i] {
            auto settings = this->index.settings;
            closeOverlay();
            settings.view = modeViews[i];
            applySettings(settings);
        });
    }
    sort = new ui::CaptionDropdown(this);
    sort->setObjectName("librarySort");
    sort->label = strings::get("library.sort_heading");
    progress = new ui::LoadingIndicator(ui::LoadingIndicator::Style::Squares, this);
    progress->setObjectName("libraryScanProgress");
    progress->hide();
    pages = new BookPages(coverPath, this);
    pager = new ui::PagerBar(this, "library");
    empty = buildEmpty();
    throttle = new QTimer(this);
    throttle->setSingleShot(true);
    throttle->setInterval(metrics::throttleMilliseconds);
    connect(throttle, &QTimer::timeout, this, [this] { rebuild(true); });

    connect(search, &QPushButton::clicked, this, [this] { setSearching(true); });
    connect(closeSearch, &QPushButton::clicked, this, [this] { setSearching(false); });
    connect(query, &QLineEdit::textChanged, this, [this] {
        pages->page = 0;
        rebuild(false);
    });
    connect(query, &QLineEdit::returnPressed, this, [this] {
        if (keyboard)
            keyboard->hide();
    });
    connect(more, &QPushButton::clicked, this, &LibraryView::showMoreSheet);
    connect(sort, &QPushButton::clicked, this, [this] {
        if (sortSheet && sortSheet->isVisible()) {
            closeOverlay();
            return;
        }
        hideSearchKeyboard();
        if (!sortSheet) {
            sortSheet = new SortSheet(this);
            setDark(dark);
            sortSheet->sorts->chosen = [this](int choice) {
                auto settings = this->index.settings;
                settings.sort = Sort(choice);
                applySettings(settings);
                closeOverlay();
            };
            sortSheet->filters->chosen = [this](int choice) {
                auto settings = this->index.settings;
                settings.hideFinished = choice == 1;
                applySettings(settings);
                closeOverlay();
            };
            sortSheet->covers->chosen = [this](int choice) {
                auto settings = this->index.settings;
                settings.coverSize = CoverSize(choice);
                applySettings(settings);
                closeOverlay();
            };
        }
        sortSheet->sorts->setCurrent(int(this->index.settings.sort));
        sortSheet->filters->setCurrent(this->index.settings.hideFinished ? 1 : 0);
        sortSheet->covers->setCurrent(int(this->index.settings.coverSize));
        const int top = chrome::actionHeight + chrome::toolStripHeight;
        sortSheet->arrange(isShortHeight(height(), ui::density()),
                           this->index.settings.view == View::Grid);
        sortSheet->setGeometry(0, top, width(), sortSheet->sizeHint().height());
        sortSheet->show();
        sortSheet->raise();
        sort->open = true;
    });
    pager->onTurn(this, [this](int direction) {
        pages->page = pager->turnTarget(direction);
        rebuild(true);
    });
    pages->openRequested = [this](const QString &key) {
        const auto book = this->index.books.constFind(key);
        if (book == this->index.books.constEnd() || book->hidden)
            return;
        closeOverlay();
        if (openBook)
            openBook(key);
    };
    pages->holdRequested = [this](const QString &key) {
        const auto book = this->index.books.constFind(key);
        if (book != this->index.books.constEnd() && !book->hidden)
            showBookMenu(key);
    };
    pages->turnRequested = [this](int direction) {
        if (pages->pageCount() > 1) {
            pages->page = pager->turnTarget(direction);
            rebuild(true);
        }
    };
    setDark(false);
    rebuild(false);
}

LibraryView::~LibraryView()
{
    // The word store finishes its queued words before it goes.
    mainthread::AllowBlocking allow("library save");
    savedWords.reset();
}

void LibraryView::setKeyboardFactory(KeyboardFactory factory)
{
    keyboard = factory ? factory(this, query) : nullptr;
    if (!keyboard)
        return;
    keyboard->setSubmitText(strings::get("search_panel.search"));
    keyboard->submitted = [this] { hideSearchKeyboard(); };
    if (searching)
        keyboard->show();
}

QWidget *LibraryView::buildEmpty()
{
    // Short windows, such as a phone in landscape, scroll this page.
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName("libraryEmpty");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(scroll->viewport(), QScroller::LeftMouseButtonGesture);
    auto *page = new QWidget;
    page->setObjectName("libraryEmptyPage");
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(metrics::emptyMargin, metrics::emptyMargin, metrics::emptyMargin,
                              metrics::emptyMargin);
    auto *content = new QWidget(page);
    content->setMaximumWidth(metrics::emptyWidth);
    content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    outer->addStretch(1);
    auto *across = new QHBoxLayout;
    across->addStretch(1);
    across->addWidget(content, 100);
    across->addStretch(1);
    outer->addLayout(across);
    outer->addStretch(2);
    auto *message = new kobalt::ui::InterfaceLabel(strings::get("library.empty_title"), page);
    message->setObjectName("libraryEmptyTitle");
    // Italic glyphs overhang the label's text metrics on both axes.
    message->setMargin(ui::px(8));
    message->setWordWrap(true);
    message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setTreeLook(message, ui::looks::brand(metrics::message, true).transparent());
    column->addWidget(message);
    column->addSpacing(ui::px(24));
    const auto instructions = fixedBookFolder.isEmpty()
            ? strings::get("library.empty_body")
            : strings::get("library.fixed_folder_body").arg(fixedBookFolder);
    auto *body = new kobalt::ui::InterfaceLabel(instructions, page);
    body->setObjectName("libraryEmptyBody");
    body->setWordWrap(true);
    body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setTreeLook(body, ui::looks::font(metrics::body).captionInk().transparent());
    column->addWidget(body);
    column->addSpacing(ui::px(40));
    const auto button = [this, page, column](const QString &text, const char *name, bool primary,
                                             std::function<void()> action) {
        auto *created = actionButton(page, text, name, primary);
        created->setMinimumHeight(metrics::buttonHeight);
        column->addWidget(created);
        column->addSpacing(ui::metrics::spacing::row);
        connect(created, &QPushButton::clicked, this, std::move(action));
    };
    // A host picker can enter a nested event loop. Finish the button release
    // and restore its painting before opening one.
    if (fixedBookFolder.isEmpty()) {
        button(strings::get("library.open_book"), "libraryOpenBook", true, [this] {
            if (openFile)
                QTimer::singleShot(0, this, openFile);
        });
        button(strings::get("library.choose_folder"), "libraryChooseFolder", false, [this] {
            if (addFolder)
                QTimer::singleShot(0, this, addFolder);
        });
    } else {
        button(strings::get("library.rescan_books"), "libraryRescanBooks", true, [this] {
            if (rescan)
                rescan();
        });
    }
    scroll->setWidget(page);
    scroll->hide();
    return scroll;
}

void LibraryView::refresh()
{
    pages->dirty = true;
    if (folderPage && folderPage->isVisible())
        folderPage->refresh();
    // During a scan, books arrive one by one. Redraw once a second at most.
    if (scanning) {
        if (!throttle->isActive())
            throttle->start();
        return;
    }
    rebuild(true);
}

void LibraryView::setScanning(bool value, int count)
{
    const bool changed = scanning != value || found != count;
    scanning = value;
    found = count;
    if (!changed)
        return;
    if (!scanning) {
        throttle->stop();
        rebuild(true);
    } else if (!throttle->isActive())
        throttle->start();
}

void LibraryView::cacheCover(const Book &book, const QImage &image)
{
    pages->covers.insert(BookPages::coverKey(book), new QImage(image));
}

QImage LibraryView::cachedCover(const QString &key, bool readFile) const
{
    const auto book = index.books.constFind(key);
    if (book == index.books.constEnd() || book->cover.isEmpty())
        return {};
    const auto *image = readFile ? pages->cover(book.value())
                                 : pages->covers.object(BookPages::coverKey(book.value()));
    if (!image || image->width() > coverSize.width() || image->height() > coverSize.height())
        return {};
    return *image;
}

void LibraryView::setDark(bool value)
{
    dark = value;
    const auto colors = ui::readerPalette(palette(), dark, ui::interfacePalette(this),
                                          ui::softerDividers(this));
    setProperty("reader_dark", dark);
    ui::applyReaderPalette(this, colors);
    for (auto *widget : findChildren<QWidget *>()) {
        ui::applyReaderPalette(widget, colors);
        if (auto *button = qobject_cast<QPushButton *>(widget))
            ui::refreshButtonIcon(button);
    }
    QWidget::update();
}

void LibraryView::showNotice(const QString &title, const QString &message)
{
    closeOverlay();
    hideSearchKeyboard();
    auto *notice = new ui::NoticeModal(this, { message, title, {} },
                                       { strings::get("common.ok"), "libraryNoticeOk" });
    overlay = notice;
    connect(notice->primaryButton(), &QPushButton::clicked, this, &LibraryView::closeOverlay);
    notice->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    notice->setGeometry(rect());
    notice->show();
    notice->raise();
    notice->setFocus();
}

void LibraryView::pageButton(int direction)
{
    if (!isVisible() || !isEnabled() || overlay || (sortSheet && sortSheet->isVisible())
        || (moreSheet && moreSheet->isVisible()))
        return;
    if (about && about->isVisible()) {
        about->pageButton(direction);
        return;
    }
    ui::turnVisiblePageControl(
            folderPage && folderPage->isVisible() ? static_cast<QWidget *>(folderPage) : this,
            direction);
}

bool LibraryView::dismiss()
{
    if (overlay || (sortSheet && sortSheet->isVisible()) || (moreSheet && moreSheet->isVisible())) {
        closeOverlay();
        return true;
    }
    if (about && about->isVisible()) {
        about->dismiss();
        return true;
    }
    if (folderPage && folderPage->isVisible()) {
        folderPage->hide();
        return true;
    }
    if (wordPage && wordPage->isVisible()) {
        wordPage->hide();
        return true;
    }
    if (wordList && wordList->isVisible()) {
        wordList->hide();
        return true;
    }
    if (searching) {
        setSearching(false);
        return true;
    }
    return false;
}

void LibraryView::closeOverlay()
{
    if (sortSheet && sortSheet->isVisible()) {
        sortSheet->hide();
        sort->open = false;
    }
    if (moreSheet)
        moreSheet->hide();
    if (overlay) {
        overlay->hide();
        overlay->deleteLater();
        overlay = nullptr;
    }
}

void LibraryView::applySettings(const Settings &settings)
{
    if (settingsChanged)
        settingsChanged(settings);
    pages->page = 0;
    rebuild(false);
}

void LibraryView::hideSearchKeyboard()
{
    if (!searching)
        return;
    ui::clearQueryFocus(query);
    if (keyboard)
        keyboard->hide();
    else
        QGuiApplication::inputMethod()->hide();
}

void LibraryView::setSearching(bool value)
{
    searching = value;
    arrange(!pager->isHidden());
    query->setVisible(value);
    closeSearch->setVisible(value);
    search->setVisible(!value);
    if (value) {
        closeOverlay();
        query->setFocus();
        if (keyboard)
            keyboard->show();
        else
            QGuiApplication::inputMethod()->show();
    } else {
        query->clear();
        if (keyboard)
            keyboard->hide();
        else
            QGuiApplication::inputMethod()->hide();
    }
    rebuild(false);
}

void LibraryView::rebuild(bool keepPage)
{
    DiagnosticOperation timing("library-list-layout");
    const auto &settings = index.settings;
    const bool noLibrary = index.visibleCount() == 0 && !scanning
            && (fixedBookFolder.isEmpty() ? index.folders.isEmpty() : !searching);
    const auto text = searching ? query->text() : QString();
    const bool home = settings.view == View::Home;
    // Home shows the largest covers; the cover grid uses the chosen size.
    pages->coverSize = home ? CoverSize::Large : settings.coverSize;
    pages->home = home;
    // Home shows books in progress, most recently opened first.
    pages->view = home ? View::Grid : settings.view;
    const auto ordered = library::arrange(
            index, { home ? Sort::Opened : settings.sort, !home && settings.hideFinished, text });
    // The scanner can change the index before the next throttled redraw.
    pages->books.clear();
    pages->books.reserve(ordered.size());
    for (const auto *book : ordered)
        if (!home || book->status() == Status::Reading)
            pages->books.append(*book);
    if (!keepPage)
        pages->page = 0;
    pages->dirty = true;
    pages->emptyText = !pages->books.isEmpty()                ? QString()
            : searching && !query->text().trimmed().isEmpty() ? strings::get("library.no_matches")
            : home && index.visibleCount()                    ? strings::get("library.home_empty")
            : settings.hideFinished && index.visibleCount() ? strings::get("library.nothing_shown")
                                                            : strings::get("library.empty_folders");
    for (int i = 0; i < modes.size(); ++i)
        modes[i]->setChecked(settings.view == modeViews[i]);
    const char *sortNames[] = { "library.sort_opened", "library.sort_added", "library.sort_title",
                                "library.sort_author", "library.sort_series" };
    auto *sortButton = sort;
    sortButton->busy = scanning;
    // Home has its own order, so its caption names the view instead of a sort.
    sortButton->plain = home;
    sortButton->setText(scanning       ? strings::get("library.scanning").arg(found)
                                : home ? strings::get("library.now_reading")
                                       : strings::get(sortNames[int(settings.sort)]));
    sortButton->setEnabled(!scanning && !home);
    if (scanning && !progress->isRunning())
        progress->start(0);
    else if (!scanning)
        progress->stop();
    if (pages->view == View::List) {
        // Decide whether a pager is needed before measuring the list. Otherwise
        // its previous visibility can leave an unnecessary page or stale count.
        const int available = qMax(1, height() - chrome::actionHeight - chrome::toolStripHeight);
        const auto cells = listCells(size(), available);
        const int capacity = cells.width() * cells.height();
        arrange(pages->books.size() > capacity);
    }
    const int count = pages->pageCount();
    pager->setPage(pages->page, count, {}, true);
    arrange(count > 1);
    empty->setVisible(noLibrary);
    if (noLibrary && !(about && about->isVisible()))
        empty->raise();
    sort->setVisible(!noLibrary);
    for (auto *mode : modes)
        mode->setVisible(!noLibrary);
    sort->update();
    pages->QWidget::update();
    QWidget::update();
}

void LibraryView::arrange(bool showPager)
{
    const int bar = chrome::actionHeight - chrome::heavyRule;
    int x = width();
    if (!searching) {
        x -= chrome::cellWidth;
        more->setGeometry(x, 0, chrome::cellWidth, bar);
    }
    more->setVisible(!searching);
    x -= chrome::cellWidth;
    (searching ? static_cast<QWidget *>(closeSearch) : static_cast<QWidget *>(search))
            ->setGeometry(x, 0, chrome::cellWidth, bar);
    const int left = 0;
    query->setGeometry(left, 0, qMax(1, x - left), bar);
    query->setTextMargins(chrome::inset, 0, chrome::inset, 0);
    const int toolbarTop = chrome::actionHeight;
    for (int i = 0; i < modes.size(); ++i)
        modes[i]->setGeometry(width() - (modes.size() - i) * metrics::modeWidth, toolbarTop,
                              metrics::modeWidth,
                              chrome::toolStripHeight - ui::metrics::control::border);
    sort->setGeometry(0, toolbarTop, qMax(1, width() - modes.size() * metrics::modeWidth),
                      chrome::toolStripHeight - ui::metrics::control::border);
    const auto hint = progress->sizeHint();
    auto *sortButton = sort;
    // As the reader's tabs drop labels that do not fit, scan progress gives
    // way to a caption that large text makes too wide to sit beside it.
    const bool squares = sortButton->busy && sortButton->fitsBeside(hint.width());
    sortButton->progressWidth = squares ? hint.width() : 0;
    progress->setGeometry(chrome::inset, toolbarTop + (chrome::toolStripHeight - hint.height()) / 2,
                          hint.width(), hint.height());
    progress->setVisible(squares);
    const int top = toolbarTop + chrome::toolStripHeight;
    const int bottom = showPager ? height() - chrome::actionHeight : height();
    const int gap = pages->view == View::List ? 0 : ui::px(8);
    pages->setGeometry(0, top + gap, width(), qMax(1, bottom - top - gap));
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setVisible(showPager);
    empty->setGeometry(0, chrome::actionHeight, width(), qMax(1, height() - chrome::actionHeight));
    if (folderPage)
        folderPage->setGeometry(rect());
    if (about)
        about->setGeometry(rect());
    if (overlay)
        overlay->setGeometry(rect());
}

void LibraryView::resizeEvent(QResizeEvent *)
{
    pages->dirty = true;
    arrange(!pager->isHidden());
    rebuild(true);
    if (keyboard)
        keyboard->place();
}

void LibraryView::hideEvent(QHideEvent *event)
{
    if (keyboard)
        keyboard->hide();
    ui::Panel::hideEvent(event);
}

void LibraryView::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    // The reader style sheet on this root widget keeps its own text color, so
    // take the ink from the theme rather than the palette.
    const auto &ink = ui::themeColors(this).ink;
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule, ink);
    painter.fillRect(0,
                     chrome::actionHeight + chrome::toolStripHeight - ui::metrics::control::border,
                     width(), ui::metrics::control::border, ui::dividerColor(this));
    if (searching)
        return;
    const int bar = chrome::actionHeight - chrome::heavyRule;
    const int left = chrome::inset;
    // Search and More take the right of the header.
    const int right = width() - 2 * chrome::cellWidth - chrome::inset;
    auto titleFont = ui::brandFont(chrome::titleText);
    painter.setFont(titleFont);
    painter.setPen(ink);
    const auto heading = strings::get("library.title");
    const int titleWidth =
            qMin(ui::interfaceTextWidth(heading, painter.font()), qMax(1, right - left));
    ui::drawInterfaceText(painter, QRect(left, 0, titleWidth, bar),
                          ui::elideInterfaceText(heading, painter.font(), qMax(1, right - left)),
                          Qt::AlignLeft | Qt::AlignVCenter);
    const int shown = index.visibleCount();
    painter.setFont(ui::interfaceFont(chrome::countText));
    painter.setPen(ui::noteColor(this));
    const int countLeft = left + titleWidth + ui::px(24);
    if (right > countLeft)
        ui::drawInterfaceText(
                painter, QRect(countLeft, 0, right - countLeft, bar),
                ui::elideInterfaceText(countText(shown), painter.font(), right - countLeft),
                Qt::AlignRight | Qt::AlignVCenter);
}

void LibraryView::showBookMenu(const QString &key)
{
    closeOverlay();
    const auto found = index.books.constFind(key);
    if (found == index.books.constEnd())
        return;
    const auto &book = found.value();
    ui::ActionMenuHeader header;
    header.image = book.cover.isEmpty() ? QImage() : QImage(coverPath(book.cover));
    if (header.image.isNull()) {
        // A book without a cover shows the same drawing as in the views.
        header.image = QImage(ui::metrics::actionMenu::thumbnailWidth,
                              ui::metrics::actionMenu::thumbnailHeight, QImage::Format_RGB32);
        QPainter painter(&header.image);
        const auto &colors = ui::themeColors(this);
        BookPages::paintPlainCover(painter, header.image.rect(), book, colors.ink, colors.paper);
    }
    header.title = book.displayTitle();
    header.detail = book.author;
    QStringList caption{ statusText(book) };
    if (!book.series.isEmpty())
        caption.append(seriesText(book));
    header.caption = caption.join(QStringLiteral(" · "));
    const auto status = book.status();
    QVector<ui::ActionMenuItem> items{ ui::actionItem(
            strings::get(status == Status::New ? "library.start_reading"
                                               : "library.continue_reading"),
            "libraryBookMenuOpen", ui::ControlIcon::Dictionary, [this, key] {
                if (openBook)
                    openBook(key);
            }) };
    if (status != Status::Finished)
        items.append(ui::actionItem(strings::get("library.mark_finished"), "libraryBookMenuMark",
                                    ui::ControlIcon::Check, [this, key] {
                                        if (markBook)
                                            markBook(key, Book::Mark::Finished);
                                    }));
    // The host resets the book's settings and position before marking it unread.
    if (status != Status::New)
        items.append(ui::actionItem(strings::get("library.mark_unread"), "libraryBookMenuUnread",
                                    ui::ControlIcon::Undo, [this, key] {
                                        if (markBook)
                                            markBook(key, Book::Mark::Unread);
                                    }));
    items.append(ui::actionItem(strings::get("library.remove_book"), "libraryBookMenuRemove",
                                ui::ControlIcon::Trash, [this, key] { confirmRemove(key); }));
    showMenu(new ui::ActionMenu(this, header, items), "libraryBookMenu");
}

void LibraryView::showMenu(ui::ActionMenu *menu, const char *name)
{
    hideSearchKeyboard();
    menu->setObjectName(name);
    overlay = menu;
    menu->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    menu->setGeometry(rect());
    // The book's menu is modal: a patterned backdrop covers the library.
    menu->setDimmed(true);
    menu->fitCard();
    menu->show();
    menu->raise();
    menu->setFocus();
}

void LibraryView::confirmRemove(const QString &key)
{
    closeOverlay();
    if (!index.books.contains(key))
        return;
    const auto &book = index.books[key];
    const auto *descriptionKey = book.folder.isEmpty()
            ? (singleBooksAreCopies ? strings::key("library.remove_copy_description")
                                    : strings::key("library.remove_single_book_description"))
            : strings::key("library.remove_book_description");
    auto *modal = new ui::ChoiceModal(
            this, { strings::get(descriptionKey), strings::get("library.remove_book_title"), {} },
            { strings::get("common.cancel"), "libraryRemoveCancel" },
            { strings::get("library.remove"), "libraryRemoveConfirm" });
    overlay = modal;
    connect(modal->secondaryButton(), &QPushButton::clicked, this, &LibraryView::closeOverlay);
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this, key] {
        closeOverlay();
        if (removeBook)
            removeBook(key);
    });
    modal->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    modal->setGeometry(rect());
    modal->setDimmed(true);
    modal->show();
    modal->raise();
    modal->setFocus();
}

void LibraryView::showMoreSheet()
{
    if (moreSheet && moreSheet->isVisible()) {
        closeOverlay();
        return;
    }
    closeOverlay();
    const bool words = savedWords && features::enabled(readerPreferences(), features::Words);
    if (moreSheet && moreSheetWords != words) {
        moreSheet->deleteLater();
        moreSheet = nullptr;
    }
    moreSheetWords = words;
    if (!moreSheet) {
        QVector<ui::ActionMenuItem> items;
        if (fixedBookFolder.isEmpty()) {
            items = {
                ui::actionItem(strings::get("library.add_folder"), "libraryMoreAddFolder",
                               ui::ControlIcon::FolderPlus,
                               [this] {
                                   if (addFolder)
                                       QTimer::singleShot(0, this, addFolder);
                               }),
                ui::actionItem(strings::get("library.open_book"), "libraryMoreOpenBook",
                               ui::ControlIcon::Dictionary,
                               [this] {
                                   if (openFile)
                                       QTimer::singleShot(0, this, openFile);
                               }),
                ui::actionItem(
                        strings::get("library.folders"), "libraryMoreFolders",
                        ui::ControlIcon::Folders, [this] { showFolders(); }, true),
            };
        } else {
            items.append(ui::actionItem(strings::get("library.rescan_books"), "libraryMoreRescan",
                                        ui::ControlIcon::Refresh, [this] {
                                            if (rescan)
                                                rescan();
                                        }));
        }
        if (words)
            items.append(ui::actionItem(
                    strings::get("library.my_words"), "libraryMoreWords", ui::ControlIcon::Note,
                    [this] { showWords(); }, true));
        items.append(ui::actionItem(
                strings::get("library.about"), "libraryMoreAbout", ui::ControlIcon::About,
                [this] { showAbout(); }, true));
        if (chooseResourceFolder)
            items.insert(items.size() - 1,
                         ui::actionItem(
                                 strings::get("library.resource_folders"),
                                 "libraryMoreResourceFolders", ui::ControlIcon::Folders,
                                 [this] { showResourceFolders(); }, true));
        if (openPocketBookIntegration)
            items.append(ui::actionItem(
                    strings::get("pocketbook.integration"), "libraryPocketBookIntegration",
                    ui::ControlIcon::Settings,
                    [this] {
                        closeOverlay();
                        QTimer::singleShot(0, this, openPocketBookIntegration);
                    },
                    true));
        if (exitApp)
            items.append(ui::actionItem(strings::get("reader.exit"), "libraryMoreExit",
                                        ui::ControlIcon::Close,
                                        [this] { QTimer::singleShot(0, this, exitApp); }));
        moreSheet = new ui::ActionMenu(this, {}, items);
        moreSheet->setObjectName("libraryMoreSheet");
        moreSheet->dismissed = [this] { closeOverlay(); };
        moreSheet->setDimmed(true);
        setDark(dark);
    }
    moreSheet->setGeometry(rect());
    moreSheet->fitCard();
    moreSheet->show();
    moreSheet->raise();
    moreSheet->setFocus();
}

void LibraryView::showResourceFolders()
{
    closeOverlay();
    auto *modal = new ui::NoticeModal(this,
                                      { strings::get("library.resource_folders_description"),
                                        strings::get("library.resource_folders"),
                                        {} },
                                      { strings::get("common.ok"), "libraryResourceFoldersClose" });
    modal->setObjectName("libraryResourceFolders");
    overlay = modal;
    const auto labels = resourceFolderLabels ? resourceFolderLabels() : QStringList();
    const char *keys[] = { "library.dictionary_folder", "library.font_folder",
                           "library.icon_folder" };
    for (int kind = 0; kind < 3; ++kind) {
        auto *row = new ui::ListRow(modal->card());
        row->setObjectName(QString("libraryResourceFolder%1").arg(kind));
        row->setTitle(strings::get(keys[kind]));
        const auto label = labels.value(kind);
        row->setDetail(label.isEmpty() ? strings::get("library.folder_not_selected") : label);
        row->setFixedHeight(row->sizeHint().height());
        row->setAccessory(ui::ListRow::Chevron{});
        if (!label.isEmpty()) {
            auto *clear = row->addAction(QString("libraryResourceFolderClear%1").arg(kind),
                                         strings::get("library.clear_folder"));
            connect(clear, &QPushButton::clicked, this, [this, kind] {
                if (chooseResourceFolder)
                    chooseResourceFolder(kind, true);
                showResourceFolders();
            });
        }
        connect(row, &QPushButton::clicked, this, [this, kind] {
            closeOverlay();
            if (chooseResourceFolder)
                chooseResourceFolder(kind, false);
        });
        modal->card()->rows()->insertWidget(modal->card()->rows()->count() - 1, row);
    }
    connect(modal->primaryButton(), &QPushButton::clicked, this, [this] { closeOverlay(); });
    modal->dismissed = [this] { closeOverlay(); };
    setDark(dark);
    modal->setGeometry(rect());
    modal->show();
    modal->raise();
    modal->setFocus();
}

void LibraryView::showAbout()
{
    if (!about)
        about = new AboutScreen(this, checkForUpdate, updatePreference);
    about->setGeometry(rect());
    setDark(dark);
    about->open();
}

void LibraryView::showFolders()
{
    if (!folderPage) {
        folderPage = new FolderPage(index, this);
        connect(folderPage->back, &QPushButton::clicked, folderPage, &QWidget::hide);
        connect(folderPage->add, &QPushButton::clicked, this, [this] {
            if (addFolder)
                QTimer::singleShot(0, this, addFolder);
        });
        connect(folderPage->rescan, &QPushButton::clicked, this, [this] {
            if (rescan)
                rescan();
        });
        connect(folderPage->check, &QCheckBox::toggled, this, [this](bool checked) {
            if (checked == index.settings.checkAtStart)
                return;
            auto settings = index.settings;
            settings.checkAtStart = checked;
            if (settingsChanged)
                settingsChanged(settings);
        });
        folderPage->removeRequested = [this](const QString &key) {
            if (removeFolder)
                removeFolder(key);
        };
        setDark(dark);
    }
    folderPage->setGeometry(rect());
    folderPage->refresh();
    // Rows added by refresh take the theme too.
    setDark(dark);
    folderPage->show();
    folderPage->raise();
}

void LibraryView::setWordsDirectory(const QString &directory)
{
    if (directory.isEmpty() || !annotationDatabaseEnabled())
        return;
    savedWords = std::make_unique<SavedWords>(directory);
    if (savedWordsDirectory != directory)
        preferencesRead = false;
    savedWordsDirectory = directory;
    savedWords->changed = [this] {
        if (wordList && wordList->isVisible())
            showWords();
    };
}

const QJsonObject &LibraryView::readerPreferences()
{
    // A standalone Library without a host snapshot reads its profile once.
    if (!preferencesRead) {
        savedPreferences = savedWordsDirectory.isEmpty()
                ? QJsonObject()
                : storage::readPreferences(storage::Paths{ savedWordsDirectory }.preferences())
                          .object;
        preferencesRead = true;
    }
    return savedPreferences;
}

void LibraryView::showWords()
{
    if (!wordList) {
        wordList = new WordList(this, WordList::Scope::Library);
        wordList->back = [this] { wordList->hide(); };
        wordList->selected = [this](const SavedWord &word) { openWord(word); };
        wordList->removeRequested = [this](const SavedWord &word) {
            savedWords->removeKey(word.book, word.storedKey);
        };
        wordPage = new WordPage(this);
        wordPage->back = [this] { wordPage->hide(); };
        wordPage->removeRequested = [this](const SavedWord &word) {
            savedWords->removeKey(word.book, word.storedKey);
            wordPage->hide();
        };
        wordPage->passageRequested = [this](const SavedWord &word) {
            const auto key = bookFor(word);
            if (key.isEmpty() || !openPassage)
                return;
            wordPage->hide();
            wordList->hide();
            openPassage(key, word.position);
        };
        setDark(dark);
    }
    wordList->setGeometry(rect());
    // Without an open book, words use the default reading font, and their
    // definitions the dictionary font when Settings chose one.
    const auto &preferences = readerPreferences();
    const auto bookFamily =
            preferences.value("default_font_face").toString(QStringLiteral("Libron"));
    const auto dictionaryFamily = preferences.value("dictionary_font_face").toString();
    wordList->setExcerptFont(bookFamily);
    wordList->setGlossFont(dictionaryFamily.isEmpty() ? bookFamily : dictionaryFamily);
    wordPage->setFonts(bookFamily, dictionaryFamily,
                       preferences.value("dictionary_font_size").toInt(100),
                       appearance::dictionaryTextAlignment(
                               preferences.value("dictionary_alignment").toString()));
    if (!wordList->isVisible())
        wordList->showLoading();
    wordList->show();
    wordList->raise();
    if (wordPage->isVisible())
        wordPage->raise();
    QPointer<LibraryView> guard(this);
    savedWords->load(
            {},
            [guard](bool ok, QVector<SavedWord> words) {
                if (guard && ok && guard->wordList)
                    guard->wordList->setWords(std::move(words), guard->savedWords.get());
            },
            SavedWords::Fields::List);
}

void LibraryView::openWord(const SavedWord &word)
{
    wordPage->setGeometry(rect());
    wordPage->open(word, bookFor(word).isEmpty() ? QString() : strings::get("words.open_passage"));
    setDark(dark);
}

QString LibraryView::bookFor(const SavedWord &word) const
{
    // A local file is checked by its fingerprint, which reads only the archive's
    // directory. An Android document can only be matched by its key.
    const auto matches = [&word](const QString &key) {
        if (!key.startsWith('/'))
            return true;
        QFile file(key);
        Publication publication;
        QString error;
        return file.open(QIODevice::ReadOnly) && publication.inspect(file, &error)
                && QString::fromLatin1(publication.fingerprint()) == word.fingerprint;
    };
    if (index.books.contains(word.sourceKey) && matches(word.sourceKey))
        return word.sourceKey;
    if (word.fingerprint.isEmpty())
        return {};
    for (auto it = index.books.cbegin(); it != index.books.cend(); ++it)
        if (it.key() != word.sourceKey && it.key().startsWith('/') && !word.title.isEmpty()
            && it.value().title.compare(word.title, Qt::CaseInsensitive) == 0 && matches(it.key()))
            return it.key();
    return {};
}
} // namespace kobalt::library
