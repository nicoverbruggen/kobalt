#include "ui/controls/panel.h"
#include "reading_card.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/paged_text.h"
#include "ui/style/fonts.h"
#include <QPainter>
#include <array>
#include <cmath>

namespace kobalt {
namespace chrome = ui::metrics::chrome;

class ReadingCard::Pointer final : public QWidget
{
public:
    explicit Pointer(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

    void aim(const QRect &card, const QPoint &anchor, Qt::Edge edge, int depth)
    {
        const int half = depth;
        const int border = ui::metrics::control::border;
        const int base = 2 * half - 1;
        // Keep the triangle's base clear of the card corners.
        const int x = qBound(card.left() + half, anchor.x(), card.right() - half);
        const int y = qBound(card.top() + half, anchor.y(), card.bottom() - half);
        switch (edge) {
        case Qt::LeftEdge:
            setGeometry(card.left() - depth, y - half, depth + border, 2 * half + 1);
            triangle = QPolygon(QVector<QPoint>{ { depth, 0 }, { 0, half }, { depth, 2 * half } });
            opening = QRect(depth, 1, border, base);
            break;
        case Qt::RightEdge:
            setGeometry(card.right() - border + 1, y - half, depth + border, 2 * half + 1);
            triangle = QPolygon(QVector<QPoint>{
                    { border - 1, 0 }, { depth + border - 1, half }, { border - 1, 2 * half } });
            opening = QRect(0, 1, border, base);
            break;
        case Qt::TopEdge:
            setGeometry(x - half, card.top() - depth, 2 * half + 1, depth + border);
            triangle = QPolygon(QVector<QPoint>{ { 0, depth }, { half, 0 }, { 2 * half, depth } });
            opening = QRect(1, depth, base, border);
            break;
        case Qt::BottomEdge:
            setGeometry(x - half, card.bottom() - border + 1, 2 * half + 1, depth + border);
            triangle = QPolygon(QVector<QPoint>{
                    { 0, border - 1 }, { half, depth + border - 1 }, { 2 * half, border - 1 } });
            opening = QRect(1, 0, base, border);
            break;
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto paper = palette().color(QPalette::Window);
        // Cover the entire card rule under the pointer base, including its inner pixels.
        painter.fillRect(opening, paper);
        painter.setBrush(paper);
        painter.setPen(Qt::NoPen);
        painter.drawPolygon(triangle);
        painter.setPen(QPen(palette().color(QPalette::WindowText), ui::metrics::control::border));
        painter.drawPolyline(triangle);
    }

private:
    QPolygon triangle;
    QRect opening;
};

ReadingCard::ReadingCard(QWidget *parent, const char *sizeButtonName)
    : ui::Panel(parent, Qt::TopEdge),
      sizeButton(new ui::CellButton(ui::ControlIcon::CollapsePanel, this)),
      pointer(new Pointer(parent))
{
    sizeButton->setObjectName(sizeButtonName);
    sizeButton->setRule(Qt::LeftEdge);
    sizeButton->hide();
    connect(sizeButton, &QPushButton::clicked, this, [this] {
        if (!canResizeCard())
            return;
        setCardExpanded(!expanded);
        relayoutKeepingPlace();
        if (cardSizeChanged)
            cardSizeChanged(expanded);
    });
}

ReadingCard::~ReadingCard()
{
    delete pointer.data();
}

void ReadingCard::changeEvent(QEvent *event)
{
    ui::Panel::changeEvent(event);
    if (event->type() == QEvent::ParentChange && pointer)
        pointer->setParent(parentWidget());
}

void ReadingCard::relayoutKeepingPlace()
{
    if (retainedTextPosition < 0)
        retainedTextPosition = text->pageStartPosition();
    resizeTextPosition = retainedTextPosition;
    relayoutCard();
    resizeTextPosition = -1;
}

void ReadingCard::turnTextPage(int direction)
{
    retainedTextPosition = -1;
    text->setPage(text->page() + direction);
}

bool ReadingCard::availableFor(QSize screen, int ppi)
{
    if (ppi <= 0 || screen.isEmpty() || isPhoneScreen(screen, ppi))
        return false;
    // Panel densities are rounded. Treat a diagonal that rounds to six inches
    // at the usual tenth-inch device size as six inches.
    return std::hypot(screen.width(), screen.height()) >= 5.95 * ppi;
}

QFont ReadingCard::bodyFont(const QString &family, int percent)
{
    QFont font = ui::interfaceFont(qMax(1, qRound(int(chrome::labelText) * percent / 100.0)));
    if (!family.isEmpty())
        font.setFamily(family);
    return font;
}

int ReadingCard::bodyLineHeight(int percent, bool customFont)
{
    const int height = 100 + qMax(0, percent - 100) / 2;
    return customFont ? (height * 120 + 50) / 100 : (height > 100 ? height : 0);
}

void ReadingCard::setBodyFont(ui::PagedText &text, const QString &bookFamily,
                              const QString &customFamily, int percent, int weight)
{
    text.setTextFont(bodyFont(customFamily.isEmpty() ? bookFamily : customFamily, percent), weight);
    text.setMinimumLineHeight(bodyLineHeight(percent, !customFamily.isEmpty()));
}

void ReadingCard::setCardMode(bool enabled, bool preferExpanded)
{
    available = enabled;
    setCardExpanded(!available || preferExpanded);
}

void ReadingCard::setCardExpanded(bool value)
{
    expanded = value;
    sizeButton->setGlyph(expanded ? ui::ControlIcon::CollapsePanel : ui::ControlIcon::ExpandPanel);
    const auto label = strings::get(expanded ? "reading_card.collapse" : "reading_card.expand");
    sizeButton->setAccessibleName(label);
    sizeButton->setToolTip(label);
}

int ReadingCard::cardBorder() const
{
    return card ? int(ui::metrics::control::border) : 0;
}

void ReadingCard::useSheet(Qt::Edge edge)
{
    card = false;
    pointer->hide();
    setEdgeWidth(chrome::heavyRule);
    setEdges(edge);
}

bool ReadingCard::placeCard(QRect area, const QRect &anchor, bool vertical, QSize minimum)
{
    compactFits = false;
    if (!available)
        return false;
    const int pointerDepth = ui::px(16);
    const int anchorGap = pointerDepth + ui::px(7);
    const int inset = ui::px(20);
    area.adjust(inset, inset, -inset, -inset);
    if (!area.intersects(anchor) || area.width() < minimum.width()
        || area.height() < minimum.height())
        return false;

    const auto screen = parentWidget()->size();
    const bool useAvailableWidth =
            std::hypot(screen.width(), screen.height()) < 7.95 * readingPpi.load();
    const int preferredWidth = useAvailableWidth ? area.width() : ui::px(720);
    const QSize preferred(qBound(minimum.width(), preferredWidth, area.width()),
                          qBound(minimum.height(), ui::px(600), area.height()));

    struct Space
    {
        Qt::Edge pointerEdge;
        QRect room;
    };

    Space left{ Qt::RightEdge, area };
    left.room.setRight(anchor.left() - anchorGap - 1);
    Space right{ Qt::LeftEdge, area };
    right.room.setLeft(anchor.right() + anchorGap + 1);
    Space above{ Qt::BottomEdge, area };
    above.room.setBottom(anchor.top() - anchorGap - 1);
    Space below{ Qt::TopEdge, area };
    below.room.setTop(anchor.bottom() + anchorGap + 1);
    if (left.room.width() < right.room.width())
        std::swap(left, right);
    if (above.room.height() < below.room.height())
        std::swap(above, below);
    const auto spaces = vertical && !useAvailableWidth
            ? std::array<Space, 4>{ left, right, above, below }
            : std::array<Space, 4>{ above, below, left, right };

    for (const auto &space : spaces) {
        const auto room = area.intersected(space.room);
        if (room.width() < minimum.width() || room.height() < minimum.height())
            continue;
        compactFits = true;
        if (expanded)
            return false;
        QSize size = preferred.boundedTo(room.size());
        size.setHeight(fittedCardHeight(size));
        const auto center = anchor.center();
        int x = qBound(room.left(), center.x() - size.width() / 2, room.right() - size.width() + 1);
        int y = qBound(room.top(), center.y() - size.height() / 2,
                       room.bottom() - size.height() + 1);
        if (space.pointerEdge == Qt::RightEdge)
            x = room.right() - size.width() + 1;
        else if (space.pointerEdge == Qt::LeftEdge)
            x = room.left();
        else if (space.pointerEdge == Qt::BottomEdge)
            y = room.bottom() - size.height() + 1;
        else
            y = room.top();

        card = true;
        setEdgeWidth(ui::metrics::control::border);
        setEdges(ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge);
        setGeometry(QRect(QPoint(x, y), size));
        pointer->aim(geometry(), center, space.pointerEdge, pointerDepth);
        if (isVisible()) {
            pointer->show();
            pointer->raise();
        }
        return true;
    }
    return false;
}

void ReadingCard::showEvent(QShowEvent *event)
{
    ui::Panel::showEvent(event);
    pointer->setVisible(card);
    if (card)
        pointer->raise();
}

void ReadingCard::hideEvent(QHideEvent *event)
{
    pointer->hide();
    ui::Panel::hideEvent(event);
}
} // namespace kobalt
