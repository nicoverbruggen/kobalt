#pragma once
#include "ui/style/rich_text.h"
#include <QColor>
#include <QFont>
#include <QRectF>
#include <QStringList>
#include <memory>

class QPainter;

namespace kobalt::reader {
enum class SleepStatus;

namespace sleep_style {
// The designs were drawn on the six-inch 1072 × 1448 screen. Their positions
// and sizes are kept in hundredths of that screen, inside the largest frame
// of the same shape that fits the screen, so they scale with it as the cover
// does. x and sizes are hundredths of the frame width, y of its height.
struct Frame
{
    QRectF box;
    qreal u = 1, v = 1;

    explicit Frame(QSize size)
    {
        const QSizeF shape = QSizeF(1072, 1448).scaled(QSizeF(size), Qt::KeepAspectRatio);
        box = QRectF(
                QPointF((size.width() - shape.width()) / 2, (size.height() - shape.height()) / 2),
                shape);
        u = box.width() / 100;
        v = box.height() / 100;
    }

    qreal x(qreal hundredths) const { return box.left() + hundredths * u; }

    qreal y(qreal hundredths) const { return box.top() + hundredths * v; }

    qreal right(qreal hundredths) const { return box.right() - hundredths * u; }

    qreal bottom(qreal hundredths) const { return box.bottom() - hundredths * v; }

    int px(qreal hundredths) const { return qMax(1, qRound(hundredths * u)); }
};

struct Palette
{
    QColor paper, ink, gray, soft;
};

Palette palette(bool dark);
void paper(QPainter &painter, QSize size, const Palette &colors);

QFont mono(qreal pixels, qreal spacingEm);
QFont sans(qreal pixels);
QFont serif(qreal pixels, bool italic = false);
// ui::initializeInterfaceFonts() registers both Jost faces.
QFont jost(qreal pixels, bool bold = false);
QFont body(const QString &family, qreal pixels);

void text(QPainter &painter, const QFont &font, const QColor &color, const QRectF &area,
          const QString &value, Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignVCenter);
// Draws one line so its baseline sits at `baseline`, like SVG text.
void baselineText(QPainter &painter, const QFont &font, const QColor &color, QPointF baseline,
                  const QString &value, Qt::Alignment horizontal = Qt::AlignHCenter);
int lineHeight(const QFont &font);

// The battery percentage and its icon, as one line. Returns its width.
qreal batteryWidth(const QFont &font, int percent);
// The middle of the letters of `value`, for a line whose box starts at `top`.
// Line boxes leave room for descenders, so their middle sits above the ink.
qreal inkMiddle(const QFont &font, qreal top, const QString &value);
// `iconFirst` puts the icon on the left.
void battery(QPainter &painter, const QFont &font, const QColor &ink, const QColor &paper,
             QPointF leftCentre, int percent, SleepStatus status, bool iconFirst = false);

// Never split a surrogate pair or a combining sequence when shortening metadata.
QString shortened(const QString &value, int length);
QString metadata(const QString &value);
// Breaks `value` at spaces into at most `count` lines of `width`. The last line
// is cut short with an ellipsis when the text does not fit.
QStringList wrapLines(const QString &value, const QFont &font, int width, int count);

// Lays out wrapped text, optionally with HTML for an italic title.
struct Block
{
    ui::PrivateRichText layout;
    int height = 0, width = 0;
};

std::unique_ptr<Block> block(const QString &html, const QFont &font, qreal width,
                             qreal lineSpacing = 0);
void drawBlock(QPainter &painter, const Block &value, QPointF topLeft, const QColor &color);

QString escaped(const QString &value);
std::unique_ptr<Block> titleBlock(const QString &value, const QFont &font, qreal width,
                                  qreal height, qreal spacing);

// Text spread evenly around a circle, starting at nine o'clock and running
// clockwise over the top, like SVG text on a circular path.
void ringText(QPainter &painter, const QFont &font, const QColor &color, QPointF centre,
              qreal radius, qreal length, const QString &value);
} // namespace sleep_style
} // namespace kobalt::reader
