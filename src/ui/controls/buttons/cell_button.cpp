#include "cell_button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>
#include <QStringList>

namespace kobalt::ui {
namespace {
QStringList cellLabelLines(const QString &text, const QFont &font, int available)
{
    return { elideInterfaceText(text, font, available) };
}
} // namespace

CellButton::CellButton(ControlIcon icon, QWidget *parent, int iconPixels)
    : Button(parent), glyph(icon), iconPixels(iconPixels)
{
    setFocusPolicy(Qt::NoFocus);
}

QSize CellButton::sizeHint() const
{
    if (text().isEmpty())
        return { metrics::chrome::cellWidth
                         + (dropdownIndicator ? px(8) + int(metrics::chrome::selectorIcon) : 0),
                 metrics::chrome::actionHeight };
    // Paint with our own font; the reader's button style sets a larger size.
    QFont label = interfaceFont(metrics::chrome::countText);
    label.setCapitalization(QFont::AllUppercase);
    return { metrics::chrome::inset + trailingInset + interfaceTextWidth(text().toUpper(), label)
                     + metrics::chrome::selectorGap + iconPixels,
             metrics::chrome::actionHeight };
}

int CellButton::widthForLabel(int maximumWidth) const
{
    if (text().isEmpty())
        return qMin(maximumWidth, sizeHint().width());
    QFont label = interfaceFont(metrics::chrome::countText);
    label.setCapitalization(QFont::AllUppercase);
    const int reserve =
            metrics::chrome::inset + trailingInset + metrics::chrome::selectorGap + iconPixels;
    const auto lines = cellLabelLines(text().toUpper(), label, qMax(0, maximumWidth - reserve));
    int width = 0;
    for (const auto &line : lines)
        width = qMax(width, interfaceTextWidth(line, label));
    return qMin(maximumWidth, reserve + width);
}

void CellButton::paintEvent(QPaintEvent *)
{
    paintCell(true);
    if (hasFocus() && (focusPolicy() & Qt::TabFocus)) {
        QPainter painter(this);
        const int inset = metrics::list::lineInset;
        paintEdges(painter, rect().adjusted(inset, inset, -inset, -inset),
                   Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                   palette().color(QPalette::WindowText));
    }
}

void CellButton::paintCell(bool fillWhenChecked, int glyphOffset, IconRendition rendition)
{
    QPainter painter(this);
    const auto paintGlyph = [this, &painter, glyphOffset, rendition](const QRect &bounds,
                                                                     const QColor &color) {
        if (glyphMask.isNull()) {
            const auto style =
                    property("themed_icon").toBool() ? widgetIconStyle(this) : IconStyle::Plain;
            const auto box = bounds.translated(glyphOffset, 0);
            if (style != IconStyle::Plain)
                paintStyledIcon(painter, style, glyph, box, color);
            else if (rendition == IconRendition::Action)
                configuredButtonIcon({ glyph, rendition }, color, color).paint(&painter, box);
            else
                controlIcon(glyph, color).paint(&painter, box);
            return;
        }
        auto tinted = glyphMask.copy();
        QPainter tint(&tinted);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(tinted.rect(), color);
        tint.end();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(bounds.translated(glyphOffset, 0), tinted);
    };
    const bool pressed = isEnabled() && isDown();
    const bool active =
            isEnabled() && ((fillWhenChecked && isChecked()) || (pressed && !grayPress));
    const auto paper = palette().color(QPalette::Window);
    const auto ink = labelInk(this);
    if (circular) {
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal inset = int(metrics::control::border) / 2.0;
        if (active) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            painter.drawEllipse(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
        }
        paintGlyph(QRect((width() - iconPixels) / 2, (height() - iconPixels) / 2, iconPixels,
                         iconPixels),
                   active ? paper : ink);
        return;
    }
    painter.fillRect(rect(),
                     active                         ? ink
                             : pressed && grayPress ? themeColors(this).pressedPaper
                                                    : paper);
    paintEdges(painter, rect(), rule, palette().color(QPalette::Mid));
    const auto color = active ? paper : ink;
    if (text().isEmpty()) {
        const int indicator = dropdownIndicator ? int(metrics::chrome::selectorIcon) : 0;
        const int gap = dropdownIndicator ? px(8) : 0;
        const int left = (width() - iconPixels - gap - indicator) / 2;
        paintGlyph(QRect(left, (height() - iconPixels) / 2, iconPixels, iconPixels), color);
        if (dropdownIndicator)
            controlIcon(ControlIcon::Down, color)
                    .paint(&painter,
                           QRect(left + iconPixels + gap, (height() - indicator) / 2, indicator,
                                 indicator));
        return;
    }
    QFont label = interfaceFont(metrics::chrome::countText);
    label.setCapitalization(QFont::AllUppercase);
    painter.setFont(label);
    painter.setPen(color);
    const int available = qMax(0,
                               width() - metrics::chrome::inset - trailingInset
                                       - metrics::chrome::selectorGap - iconPixels);
    const auto lines = cellLabelLines(text().toUpper(), label, available);
    const int lineHeight = interfaceLineHeight(label);
    const int top = (height() - int(lines.size()) * lineHeight) / 2;
    int labelWidth = 0;
    for (int i = 0; i < lines.size(); ++i) {
        drawOpticalText(painter,
                        QRect(metrics::chrome::inset, top + i * lineHeight, available, lineHeight),
                        lines[i]);
        labelWidth = qMax(labelWidth, interfaceTextWidth(lines[i], label));
    }
    const int x = metrics::chrome::inset + labelWidth + metrics::chrome::selectorGap;
    paintGlyph(QRect(x, (height() - iconPixels) / 2, iconPixels, iconPixels), color);
}
} // namespace kobalt::ui
