#include "sleep_design_style.h"
#include "sleep_screen.h"
#include "support/percentage_text.h"
#include "support/qt_compat.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QPainter>
#include <QPalette>
#include <QTextBoundaryFinder>
#include <QtMath>
#include <cmath>
#include <functional>

namespace kobalt::reader::sleep_style {
Palette palette(bool dark)
{
    const auto colors = ui::themeColors(dark);
    return { colors.sleepPaper, colors.ink, dark ? QColor(0x7a7a7a) : QColor(0x9a9a9a),
             dark ? QColor(0x3a3a3a) : QColor(0xd8d8d8) };
}

void paper(QPainter &painter, QSize size, const Palette &colors)
{
    painter.fillRect(QRect(QPoint(), size), colors.paper);
}

QFont mono(qreal pixels, qreal spacingEm)
{
    QFont font = ui::chromeFont(qMax(1, qRound(pixels)));
    font.setLetterSpacing(QFont::AbsoluteSpacing, spacingEm * pixels);
    return font;
}

QFont sans(qreal pixels)
{
    return ui::interfaceFont(qMax(1, qRound(pixels)));
}

QFont serif(qreal pixels, bool italic)
{
    return ui::brandFont(qMax(1, qRound(pixels)), italic);
}

QFont jost(qreal pixels, bool bold)
{
    QFont font(QStringLiteral("NV Jost"));
    font.setPixelSize(qMax(1, qRound(pixels)));
    font.setBold(bold);
    return font;
}

QFont body(const QString &family, qreal pixels)
{
    QFont font(family);
    font.setPixelSize(qMax(1, qRound(pixels)));
    return font;
}

void text(QPainter &painter, const QFont &font, const QColor &color, const QRectF &area,
          const QString &value, Qt::Alignment alignment)
{
    painter.setFont(font);
    painter.setPen(color);
    ui::drawInterfaceText(painter, area.toAlignedRect(), value, alignment);
}

void baselineText(QPainter &painter, const QFont &font, const QColor &color, QPointF baseline,
                  const QString &value, Qt::Alignment horizontal)
{
    const int ascent = ui::interfaceLineAscent(font);
    const int height = ui::interfaceLineHeight(font);
    const int width = ui::interfaceTextWidth(value, font) + 2;
    qreal left = baseline.x();
    if (horizontal & Qt::AlignHCenter)
        left -= width / 2.0;
    else if (horizontal & Qt::AlignRight)
        left -= width;
    text(painter, font, color, QRectF(left, baseline.y() - ascent, width, height), value,
         Qt::AlignLeft | Qt::AlignTop);
}

int lineHeight(const QFont &font)
{
    return ui::interfaceLineHeight(font);
}

qreal batteryWidth(const QFont &font, int percent)
{
    const auto label = strings::percentage(percent);
    const qreal body = font.pixelSize() * 0.75;
    return ui::interfaceTextWidth(label, font) + font.pixelSize() * 0.35 + ui::batteryWidth(body);
}

qreal inkMiddle(const QFont &font, qreal top, const QString &value)
{
    return top + ui::interfaceLineAscent(font) + ui::interfaceInkBounds(value, font).center().y();
}

void battery(QPainter &painter, const QFont &font, const QColor &ink, const QColor &paper,
             QPointF leftCentre, int percent, SleepStatus status, bool iconFirst)
{
    const auto label = strings::percentage(percent);
    const qreal body = font.pixelSize() * 0.75;
    const qreal gap = font.pixelSize() * 0.35;
    const int labelWidth = ui::interfaceTextWidth(label, font);
    const int height = lineHeight(font);
    const qreal labelLeft =
            iconFirst ? leftCentre.x() + ui::batteryWidth(body) + gap : leftCentre.x();
    const qreal iconLeft = iconFirst ? leftCentre.x() : leftCentre.x() + labelWidth + gap;
    const QRect labelArea(qRound(labelLeft), qRound(leftCentre.y() - height / 2.0), labelWidth + 2,
                          height);
    painter.setFont(font);
    paintSleepBattery(painter, labelArea, label, iconLeft, body, percent, status, ink, paper);
}

QString shortened(const QString &value, int length)
{
    if (length >= value.size())
        return value;
    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, value);
    boundary.setPosition(qMax(0, length));
    if (!boundary.isAtBoundary())
        boundary.toPreviousBoundary();
    return value.left(qMax(0, boundary.position())).trimmed() + QChar(0x2026);
}

QString metadata(const QString &value)
{
    // Metadata can contain an entire paragraph, or malformed megabytes of text.
    // Only a small prefix can be visible; bound work before shaping it.
    return shortened(value.simplified(), 1024);
}

namespace {
QString fittedMetadata(const QString &value, const std::function<bool(const QString &)> &fits)
{
    const auto clean = metadata(value);
    if (fits(clean))
        return clean;
    int low = 0, high = clean.size();
    while (low < high) {
        const int middle = (low + high + 1) / 2;
        if (fits(shortened(clean, middle)))
            low = middle;
        else
            high = middle - 1;
    }
    return shortened(clean, low);
}
} // namespace

QStringList wrapLines(const QString &value, const QFont &font, int width, int count)
{
    QStringList lines;
    QString line;
    const auto words = metadata(value).split(QLatin1Char(' '), qt::skipEmptyParts);
    for (int index = 0; index < words.size(); ++index) {
        const auto next = line.isEmpty() ? words[index] : line + QLatin1Char(' ') + words[index];
        if (line.isEmpty() || ui::interfaceTextWidth(next, font) <= width) {
            line = next;
            continue;
        }
        if (lines.size() + 1 == count) {
            line = next;
            for (++index; index < words.size(); ++index)
                line += QLatin1Char(' ') + words[index];
            break;
        }
        lines.append(ui::elideInterfaceText(line, font, width));
        line = words[index];
    }
    if (!line.isEmpty())
        lines.append(ui::elideInterfaceText(line, font, width));
    return lines;
}

std::unique_ptr<Block> block(const QString &html, const QFont &font, qreal width, qreal lineSpacing)
{
    auto result = std::make_unique<Block>();
    result->layout.setFont(font);
    result->layout.setHtml(html);
    result->layout.layout(qMax(1, qRound(width)), 0, qRound(lineSpacing));
    result->height = result->layout.height();
    result->width = qMax(1, qRound(width));
    return result;
}

void drawBlock(QPainter &painter, const Block &value, QPointF topLeft, const QColor &color)
{
    QPalette colors;
    colors.setColor(QPalette::Text, color);
    colors.setColor(QPalette::WindowText, color);
    painter.save();
    painter.translate(topLeft);
    const QRectF bounds(0, 0, value.width, value.height);
    painter.setClipRect(bounds, Qt::IntersectClip);
    value.layout.draw(painter, bounds, colors);
    painter.restore();
}

QString escaped(const QString &value)
{
    return value.toHtmlEscaped();
}

std::unique_ptr<Block> titleBlock(const QString &value, const QFont &font, qreal width,
                                  qreal height, qreal spacing)
{
    const auto fitted = fittedMetadata(value, [&](const QString &candidate) {
        const auto measured = block(escaped(candidate), font, width, spacing);
        return measured->height <= height;
    });
    return block(escaped(fitted), font, width, spacing);
}

void ringText(QPainter &painter, const QFont &font, const QColor &color, QPointF centre,
              qreal radius, qreal length, const QString &value)
{
    if (value.isEmpty())
        return;
    QVector<int> advances;
    qreal natural = 0;
    for (const auto character : value) {
        advances.append(ui::interfaceTextWidth(QString(character), font));
        natural += advances.last();
    }
    const qreal gap = (length - natural) / value.size();
    const int ascent = ui::interfaceLineAscent(font);
    const int height = lineHeight(font);
    qreal along = gap / 2;
    painter.setFont(font);
    painter.setPen(color);
    for (int index = 0; index < value.size(); ++index) {
        const qreal middle = along + advances[index] / 2.0;
        const qreal angle = M_PI + middle / radius;
        painter.save();
        painter.translate(centre + QPointF(std::cos(angle), std::sin(angle)) * radius);
        painter.rotate(qRadiansToDegrees(angle) + 90);
        ui::drawInterfaceText(painter,
                              QRect(-advances[index], -ascent, 2 * advances[index] + 2, height),
                              QString(value[index]), Qt::AlignHCenter | Qt::AlignTop);
        painter.restore();
        along += advances[index] + gap;
    }
}

} // namespace kobalt::reader::sleep_style
