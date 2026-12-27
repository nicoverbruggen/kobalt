#pragma once
#include "library/library_index.h"
#include "ui/controls/widget_traits.h"
#include "ui/input/hold_timer.h"
#include <QCache>
#include <QImage>
#include <QWidget>
#include <functional>

namespace kobalt::ui {
struct ActionMenuHeader;
}

namespace kobalt::library {
struct ScaledCoverKey
{
    qint64 imageKey;
    int width;
    int height;

    bool operator==(const ScaledCoverKey &other) const
    {
        return imageKey == other.imageKey && width == other.width && height == other.height;
    }
};

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
inline size_t qHash(const ScaledCoverKey &key, size_t seed = 0) noexcept
#else
inline uint qHash(const ScaledCoverKey &key, uint seed = 0) noexcept
#endif
{
    seed = ::qHash(key.imageKey, seed);
    seed = ::qHash(key.width, seed) ^ (seed << 1);
    return ::qHash(key.height, seed) ^ (seed << 1);
}

// The covers on screen, drawn as one widget so a page change repaints once.
class BookPages final : public QWidget, public ui::WidgetTraits
{
public:
    static void paintPlainCover(QPainter &painter, const QRect &rect, const Book &book,
                                const QColor &ink, const QColor &paper);
    BookPages(std::function<QString(const QString &)> coverPath, QWidget *parent);
    void rebuild(const Index &index, const QString &text, bool keepPage, bool scanning);

    void invalidateLayout() { dirty = true; }

    bool isList() const { return view == View::List; }

    int bookCount() const { return books.size(); }

    int firstBook() const { return qMax(0, page * perPage - offset); }

    void keepFirstBook()
    {
        anchor = firstBook();
        dirty = true;
    }

    void resetPage()
    {
        page = offset = 0;
        anchor = -1;
    }

    bool needsPager(QSize screen, int availableHeight) const;

    int currentPage() const { return page; }

    void setPage(int value) { page = value; }

    int pageCount();

    void cacheCover(const Book &book, const QImage &image);
    QImage cachedCover(const Book &book, bool readFile);
    static ui::ActionMenuHeader menuHeader(const Book &book, QImage image, const QWidget *theme);

    std::function<void(const QString &)> openRequested, holdRequested;
    std::function<void(int)> turnRequested;

protected:
    bool event(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct Placement
    {
        QRect area, cover;
        Book book;
    };

    View view = View::Grid;
    CoverSize coverSize = CoverSize::Medium;
    QVector<Book> books;
    int page = 0, offset = 0, anchor = -1;
    QString emptyText;
    // Home starts its covers at the top and shows each book's percentage.
    bool home = false;
    // The book under a press, drawn pressed until the press ends or moves away.
    QString highlighted;
    std::function<QString(const QString &)> coverPath;
    QCache<QString, QImage> covers;
    QCache<ScaledCoverKey, QImage> scaledCovers;
    QVector<Placement> placed;
    int placedPage = -1;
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
    bool dirty = true;

    QVector<Placement> placements();
    void ensurePlaced();
    void triggerHold();
    void setHighlight(const QString &key);
    bool isHighlighted(const Placement &hit) const;
    int rowTop(int row) const;
    // Shares the space left under `rows` rows of `height`, with `gap` between
    // them, equally above, between and below the rows.
    void spread(int rows, int height, int gap);
    static QString coverKey(const Book &book);
    const QImage *cover(const Book &book);
    void layout();
    int hitAt(QPoint point) const;
    void paintCover(QPainter &painter, const QRect &box, const Book &book, const QColor &ink,
                    const QColor &paper, bool fit);
    void paintList(QPainter &painter, const QColor &ink, const QRect &dirty);
    void paintGrid(QPainter &painter, const QColor &ink, const QColor &paper, const QRect &dirty);
    static int percentHeight();
    int belowCover() const;
    QSize gridCells(int width, int height) const;
};
} // namespace kobalt::library
