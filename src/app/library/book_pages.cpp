#include "book_pages.h"
#include "library/arrangement.h"
#include "library/book_metadata.h"
#include "support/diagnostics.h"
#include "support/reading_density.h"
#include "support/percentage_text.h"
#include "ui/controls/text.h"
#include "ui/controls/icons.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QHideEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <algorithm>
#include <utility>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;
using ui::Px;

namespace metrics {
// The grid reserves a progress strip below each 2:3 cover.
inline constexpr Px smallCover{ 200 }, mediumCover{ 260 }, largeCover{ 340 };
inline constexpr Px gridGap{ 28 }, gridTop{ 28 }, gridBarGap{ 10 };
// List rows use the reader's three-line height.
inline constexpr Px thumbWidth{ 120 }, thumbHeight{ 180 }, thumbPadding{ 20 }, progressWidth{ 150 },
        barWidth{ 88 }, barHeight{ 14 };
// A held finger may drift this far, about 4 mm, before the hold becomes a drag.
inline constexpr Px holdSlop{ 48 };
inline constexpr int coverCacheEntries = 64;
inline constexpr int scaledCoverCacheBytes = 4 * 1024 * 1024;
} // namespace metrics

namespace {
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
// The line below the author: whether the file is there, and the series.
QString detailText(const Book &book)
{
    QStringList parts;
    if (book.unavailable)
        parts.append(strings::get("library.status_unavailable"));
    if (!book.series.isEmpty())
        parts.append(seriesText(book));
    return parts.join(QStringLiteral(" · "));
}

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

BookPages::BookPages(std::function<QString(const QString &)> coverPath, QWidget *parent)
    : QWidget(parent), WidgetTraits(this), coverPath(std::move(coverPath))
{
    setObjectName("libraryPages");
    setOwnsSwipes(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    covers.setMaxCost(metrics::coverCacheEntries);
    scaledCovers.setMaxCost(metrics::scaledCoverCacheBytes);
    hold.setSingleShot(true);
    hold.setInterval(ui::metrics::input::longPressMilliseconds);
    connect(&hold, &QTimer::timeout, this, [this] { triggerHold(); });
}

void BookPages::rebuild(const Index &index, const QString &text, bool keepPage, bool scanning)
{
    const auto &settings = index.settings;
    const auto previousView = view;
    const auto previousCoverSize = coverSize;
    home = settings.view == View::Home;
    // Home shows the largest covers; the cover grid uses the chosen size.
    coverSize = home ? CoverSize::Large : settings.coverSize;
    // Home shows books in progress, most recently opened first.
    view = home ? View::Grid : settings.view;
    if (previousView != view || previousCoverSize != coverSize)
        scaledCovers.clear();
    const auto filter = home        ? Filter::Reading
            : settings.hideFinished ? Filter::HideFinished
                                    : Filter::All;
    const auto ordered =
            library::arrange(index, { home ? Sort::Opened : settings.sort, filter, text });
    // The scanner can change the index before the next throttled redraw.
    books.clear();
    books.reserve(ordered.size());
    for (const auto *book : ordered)
        books.append(*book);
    if (!keepPage)
        resetPage();
    dirty = true;
    if (scanning || !books.isEmpty())
        emptyText.clear();
    else if (!text.trimmed().isEmpty())
        emptyText = strings::get("library.no_matches");
    else if (filter != Filter::All
             && std::any_of(index.books.cbegin(), index.books.cend(),
                            [](const Book &book) { return !book.hidden; }))
        emptyText =
                home ? strings::get("library.home_empty") : strings::get("library.nothing_shown");
    else
        emptyText = strings::get("library.empty_folders");
}

int BookPages::belowCover() const
{
    return metrics::gridBarGap + metrics::barHeight
            + (home ? metrics::gridBarGap + percentHeight() : 0);
}

QSize BookPages::gridCells(int width, int height) const
{
    const int room = width - 2 * chrome::inset;
    const int target = coverSize == CoverSize::Small ? int(metrics::smallCover)
            : coverSize == CoverSize::Medium         ? int(metrics::mediumCover)
                                                     : int(metrics::largeCover);
    // Choose the nearest whole number of columns and rows for the target size.
    return { qMax(2, qRound(qreal(room + metrics::gridGap) / (target + metrics::gridGap))),
             qMax(1,
                  qRound(qreal(height - metrics::gridTop + metrics::gridGap)
                         / (target * 3 / 2 + belowCover() + metrics::gridGap))) };
}

bool BookPages::needsPager(QSize screen, int availableHeight) const
{
    const auto cells = isList() ? listCells(screen, availableHeight)
                                : gridCells(screen.width(), availableHeight);
    return anchor > 0 || books.size() + offset > cells.width() * cells.height();
}

void BookPages::cacheCover(const Book &book, const QImage &image)
{
    covers.insert(coverKey(book), new QImage(image));
}

QImage BookPages::cachedCover(const Book &book, bool readFile)
{
    const auto *image = readFile ? cover(book) : covers.object(coverKey(book));
    if (!image || image->width() > library::coverSize.width()
        || image->height() > library::coverSize.height())
        return {};
    return *image;
}

ui::ActionMenuHeader BookPages::menuHeader(const Book &book, QImage image, const QWidget *theme)
{
    ui::ActionMenuHeader header;
    header.image = std::move(image);
    if (header.image.isNull()) {
        // A book without a cover shows the same drawing as in the views.
        header.image = QImage(ui::metrics::actionMenu::thumbnailWidth,
                              ui::metrics::actionMenu::thumbnailHeight, QImage::Format_RGB32);
        QPainter painter(&header.image);
        const auto &colors = ui::themeColors(theme);
        paintPlainCover(painter, header.image.rect(), book, colors.ink, colors.paper);
    }
    header.title = book.displayTitle();
    header.detail = book.author;
    QStringList caption{ statusText(book) };
    const auto detail = detailText(book);
    if (!detail.isEmpty())
        caption.append(detail);
    header.caption = caption.join(QStringLiteral(" · "));
    return header;
}

int BookPages::pageCount()
{
    layout();
    return qMax(1, pages);
}

QVector<BookPages::Placement> BookPages::placements()
{
    layout();
    QVector<Placement> result;
    const int first = firstBook();
    const int capacity = page == 0 ? perPage - offset : perPage;
    if (view == View::List) {
        for (int i = 0; i < capacity && first + i < books.size(); ++i) {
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
        for (int i = 0; i < capacity && first + i < books.size(); ++i) {
            const int column = i % columns, row = i / columns;
            const QRect area(chrome::inset + column * (cellWidth + metrics::gridGap), rowTop(row),
                             cellWidth, cellHeight);
            // A cover narrower than its column stands in the middle of it.
            const QRect cover(area.left() + (cellWidth - coverWidth) / 2, area.top(), coverWidth,
                              coverWidth * 3 / 2);
            result.append({ area, cover, books[first + i] });
        }
    }
    return result;
}

bool BookPages::event(QEvent *event)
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

void BookPages::ensurePlaced()
{
    if (dirty || laidOut != size() || placedPage != page) {
        placed = placements();
        placedPage = page;
    }
}

void BookPages::hideEvent(QHideEvent *event)
{
    // Release scaled display bitmaps while the Library is hidden behind the reader.
    scaledCovers.clear();
    QWidget::hideEvent(event);
}

void BookPages::resizeEvent(QResizeEvent *)
{
    dirty = true;
}

void BookPages::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    const auto paper = palette().color(QPalette::Window),
               ink = palette().color(QPalette::WindowText);
    painter.fillRect(event->rect(), paper);
    DiagnosticOperation timing("library-page-paint");
    ensurePlaced();
    if (placed.isEmpty() && !emptyText.isEmpty()) {
        painter.setFont(ui::interfaceFont(chrome::labelText));
        painter.setPen(ui::noteColor(this));
        ui::drawWrappedInterfaceText(
                painter, rect().adjusted(chrome::inset, 0, -chrome::inset, -height() / 3),
                emptyText, Qt::AlignCenter);
        return;
    }
    if (view == View::List)
        paintList(painter, ink, event->rect());
    else
        paintGrid(painter, ink, paper, event->rect());
}

void BookPages::mousePressEvent(QMouseEvent *event)
{
    gestureActive = true;
    // The books can change between a paint and the next press.
    ensurePlaced();
    held = false;
    start = event->pos();
    const auto hit = hitAt(start);
    pressed = hit >= 0 ? placed[hit].book.key : QString();
    if (!pressed.isEmpty())
        hold.start(event);
    setHighlight(pressed);
}

void BookPages::mouseMoveEvent(QMouseEvent *event)
{
    // These pixels are the reader's 300 PPI pixels, so the system drag
    // distance, in screen points, would cancel a hold on the slightest drift.
    if ((event->pos() - start).manhattanLength() > metrics::holdSlop) {
        hold.stop();
        setHighlight({});
    }
}

void BookPages::mouseReleaseEvent(QMouseEvent *event)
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
    ensurePlaced();
    const int released = hitAt(event->pos());
    if (!key.isEmpty() && released >= 0 && placed[released].book.key == key && openRequested)
        openRequested(key);
}

void BookPages::contextMenuEvent(QContextMenuEvent *event)
{
    ensurePlaced();
    const int hit = hitAt(event->pos());
    if (hit >= 0 && holdRequested) {
        held = true;
        hold.stop();
        setHighlight({});
        const auto key = placed[hit].book.key;
        holdRequested(key);
    }
}

void BookPages::triggerHold()
{
    if (held || pressed.isEmpty())
        return;
    ensurePlaced();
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

void BookPages::setHighlight(const QString &key)
{
    if (highlighted == key)
        return;
    const auto previous = std::exchange(highlighted, key);
    if (placed.isEmpty()) {
        update();
        return;
    }
    QRect area;
    for (const auto &hit : placed) {
        if (hit.book.key == previous || hit.book.key == highlighted)
            area = area.united(hit.area);
    }
    if (!area.isEmpty())
        update(area);
}

bool BookPages::isHighlighted(const Placement &hit) const
{
    return hit.book.key == highlighted;
}

int BookPages::rowTop(int row) const
{
    // Round boundaries, not individual heights, so every list pixel belongs
    // to a row and the final row ends exactly at the pager.
    return view == View::List ? int(qint64(row) * height() / (perPage / columns))
                              : firstTop + row * rowStep;
}

void BookPages::spread(int rows, int height, int gap)
{
    const int spare = qMax(0, this->height() - rows * height - (rows - 1) * gap) / (rows + 1);
    firstTop = spare;
    rowStep = height + gap + spare;
}

QString BookPages::coverKey(const Book &book)
{
    // Older catalogues reused cover file names when a book changed.
    return book.cover + QLatin1Char(':') + QString::number(book.modified);
}

const QImage *BookPages::cover(const Book &book)
{
    if (book.cover.isEmpty())
        return nullptr;
    const auto key = coverKey(book);
    if (auto *image = covers.object(key))
        return image->isNull() ? nullptr : image;
    // Missing or damaged files are cached as null images, so they are
    // not read again for every paint.
    DiagnosticOperation timing("library-cover-read-decode");
    auto *image = new QImage(readShelfCover(coverPath(book.cover)));
    covers.insert(key, image);
    return image->isNull() ? nullptr : image;
}

void BookPages::layout()
{
    if (!dirty && laidOut == size())
        return;
    const int previousCoverWidth = coverWidth;
    const auto previousSize = laidOut;
    dirty = false;
    laidOut = size();
    placedPage = -1;
    const int available = height();
    if (view == View::List) {
        const auto cells = listCells(parentWidget()->size(), available);
        columns = cells.width();
        perPage = columns * cells.height();
    } else {
        const int room = width() - 2 * chrome::inset, height = available - metrics::gridTop;
        const auto cells = gridCells(width(), available);
        columns = cells.width();
        const int gridRows = cells.height();
        const int below = belowCover();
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
    }
    // When the keyboard changes the page size, shorten the first page so
    // the same book starts the current page. Earlier matches remain reachable.
    if (anchor >= 0) {
        page = (anchor + perPage - 1) / perPage;
        offset = page * perPage - anchor;
        anchor = -1;
    } else if (offset >= perPage) {
        offset = 0;
    }
    pages = (books.size() + offset + perPage - 1) / perPage;
    page = qBound(0, page, qMax(0, pages - 1));
    if (previousSize != laidOut || previousCoverWidth != coverWidth)
        scaledCovers.clear();
}

int BookPages::hitAt(QPoint point) const
{
    for (int i = 0; i < placed.size(); ++i)
        if (placed[i].area.contains(point))
            return i;
    return -1;
}

void BookPages::paintPlainCover(QPainter &painter, const QRect &rect, const Book &book,
                                const QColor &ink, const QColor &paper)
{
    painter.fillRect(rect, paper);
    ui::paintEdges(painter, rect,
                   ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge, ink,
                   qMax(1, ui::px(2)));
    const int inset = qMax(4, rect.width() / 12);
    const int top = rect.top() + rect.height() / 3, bottom = rect.bottom() - rect.height() / 5;
    painter.fillRect(rect.left() + inset, top, rect.width() - 2 * inset, qMax(1, ui::px(2)), ink);
    painter.fillRect(rect.left() + inset, bottom, rect.width() - 2 * inset, qMax(1, ui::px(2)),
                     ink);
    painter.setPen(ink);
    painter.setFont(ui::brandFont(qMax(8, rect.width() / 7)));
    const QRect title(rect.left() + inset, top + inset / 2, rect.width() - 2 * inset,
                      bottom - top - inset);
    ui::drawWrappedInterfaceText(
            painter, title, book.displayTitle(), Qt::AlignLeft | Qt::AlignTop,
            qMax(1, title.height() / qMax(1, ui::interfaceLineHeight(painter.font()))));
}

void BookPages::paintCover(QPainter &painter, const QRect &box, const Book &book, const QColor &ink,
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
    if (target.isEmpty())
        return;
    if (painter.deviceTransform().type() > QTransform::TxTranslate) {
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, *image);
        painter.restore();
        return;
    }
    if (image->size() == target.size()) {
        painter.drawImage(target.topLeft(), *image);
        return;
    }
    const ScaledCoverKey key{ image->cacheKey(), target.width(), target.height() };
    if (const auto *scaled = scaledCovers.object(key)) {
        painter.drawImage(target.topLeft(), *scaled);
        return;
    }
    auto scaled = image->scaled(target.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto format =
            scaled.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32;
    if (scaled.format() != format)
        scaled = scaled.convertToFormat(format);
    const qint64 bytes = qint64(scaled.bytesPerLine()) * scaled.height();
    if (bytes > 0 && bytes <= scaledCovers.maxCost())
        scaledCovers.insert(key, new QImage(scaled), int(bytes));
    painter.drawImage(target.topLeft(), scaled);
}

void BookPages::paintList(QPainter &painter, const QColor &ink, const QRect &dirty)
{
    const auto note = ui::noteColor(this), divider = ui::dividerColor(this);
    const auto paper = palette().color(QPalette::Window);
    const auto title = ui::interfaceFont(chrome::labelText);
    const auto author = ui::interfaceFont(chrome::descriptionText);
    const auto caption = ui::captionFont();
    const int titleHeight = ui::interfaceLineHeight(title),
              authorHeight = ui::interfaceLineHeight(author),
              captionHeight = ui::interfaceLineHeight(caption);
    const int gap = ui::px(6);
    for (const auto &hit : placed) {
        const auto &area = hit.area;
        if (!area.intersects(dirty))
            continue;
        const auto &book = hit.book;
        // A pressed row turns the reader's pressed gray, as list rows do.
        if (isHighlighted(hit))
            painter.fillRect(area, palette().color(QPalette::Midlight));
        if (area.left() > 0)
            painter.fillRect(area.left(), area.top(), qMax(1, ui::px(2)), area.height(), divider);
        paintCover(painter, hit.cover, book, ink, paper, true);
        const int left = hit.cover.right() + 1 + chrome::inset,
                  right = area.right() - metrics::progressWidth;
        const int textWidth = qMax(1, right - left);
        // Center the lines the row has: title, then author and caption when present.
        const auto caption_ = detailText(book);
        const auto text = book.displayTitle();
        const int details = (book.author.isEmpty() ? 0 : gap + authorHeight)
                + (caption_.isEmpty() ? 0 : gap + captionHeight);
        const bool wrap = caption_.isEmpty() && 2 * titleHeight + details <= area.height()
                && ui::interfaceTextWidth(text, title) > textWidth;
        const int titleBlock = wrap ? 2 * titleHeight : titleHeight;
        const int linesHeight = titleBlock + details;
        int y = area.center().y() - linesHeight / 2;
        painter.setFont(title);
        painter.setPen(ink);
        const QRect bounds(left, y, textWidth, titleBlock);
        if (wrap)
            ui::drawWrappedInterfaceText(painter, bounds, text, Qt::AlignLeft | Qt::AlignVCenter,
                                         2);
        else
            ui::drawInterfaceText(painter, bounds, ui::elideInterfaceText(text, title, textWidth),
                                  Qt::AlignLeft | Qt::AlignVCenter);
        y += titleBlock + gap;
        if (!book.author.isEmpty()) {
            painter.setFont(author);
            painter.setPen(note);
            ui::drawInterfaceText(painter, QRect(left, y, textWidth, authorHeight),
                                  ui::elideInterfaceText(book.author, painter.font(), textWidth),
                                  Qt::AlignLeft | Qt::AlignVCenter);
            y += authorHeight + gap;
        }
        if (!caption_.isEmpty())
            drawCaption(painter, QRect(left, y, textWidth, captionHeight), caption_, Qt::AlignLeft,
                        ink);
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
                           ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge,
                           ink, qMax(1, ui::px(2)));
            painter.fillRect(
                    QRect(bar.left(), bar.top(), bar.width() * book.percent / 100, bar.height()),
                    ink);
        }
        painter.fillRect(area.left(), area.bottom() + 1 - qMax(1, ui::px(2)), area.width(),
                         qMax(1, ui::px(2)), divider);
    }
}

void BookPages::paintGrid(QPainter &painter, const QColor &ink, const QColor &paper,
                          const QRect &dirty)
{
    for (const auto &hit : placed) {
        if (!hit.area.intersects(dirty))
            continue;
        const auto &book = hit.book;
        paintCover(painter, hit.cover, book, ink, paper, true);
        // The grid has no text, so the label covers the bottom of the cover.
        if (book.unavailable) {
            const int height = percentHeight() + 2 * metrics::gridBarGap;
            const QRect label(hit.cover.left(), hit.cover.bottom() + 1 - height, hit.cover.width(),
                              height);
            painter.fillRect(label, paper);
            ui::paintEdges(painter, label,
                           ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge,
                           ink, qMax(1, ui::px(2)));
            drawCaption(painter, label, strings::get("library.status_unavailable"),
                        Qt::AlignHCenter, ink, chrome::numberText);
        }
        // A pressed cover gets a heavy frame along its own edge, clear of the
        // progress bar and the neighbouring covers.
        if (isHighlighted(hit))
            ui::paintEdges(painter, hit.cover,
                           ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge,
                           ink, ui::px(8));
        const QRect bar(hit.cover.left(), hit.cover.bottom() + 1 + metrics::gridBarGap,
                        hit.cover.width(), metrics::barHeight);
        if (book.status() == Status::Finished) {
            painter.fillRect(bar, ink);
            const int side = 2 * bar.height();
            QRect badge(0, 0, side, side);
            badge.moveCenter(bar.center());
            painter.fillRect(badge, ink);
            ui::paintStyledIcon(painter, ui::IconStyle::Plain, ui::ControlIcon::Check, badge,
                                paper);
        } else if (book.status() == Status::Reading) {
            ui::paintEdges(painter, bar,
                           ui::Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge,
                           ink, qMax(1, ui::px(2)));
            painter.fillRect(
                    QRect(bar.left(), bar.top(), bar.width() * book.percent / 100, bar.height()),
                    ink);
            // On its own line, the percentage always has the cover's width.
            if (home)
                drawCaption(painter,
                            QRect(bar.left(), bar.bottom() + 1 + metrics::gridBarGap, bar.width(),
                                  percentHeight()),
                            strings::percentage(book.percent), Qt::AlignLeft, ink,
                            chrome::numberText);
        }
    }
}

int BookPages::percentHeight()
{
    return ui::interfaceLineHeight(ui::captionFont(chrome::numberText));
}
} // namespace kobalt::library
