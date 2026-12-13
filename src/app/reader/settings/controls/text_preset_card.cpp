#include "ui/controls/buttons/button.h"
#include "text_preset_card.h"

#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include "app/reader/settings/text_preset_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;

using presetStyle::actionsHeight;
using presetStyle::cardHeight;
using presetStyle::holdMilliseconds;

namespace {
void drawPill(QPainter &painter, const QWidget *widget, const QRect &bounds, const QString &text,
              bool inverted)
{
    const auto ink = widget->palette().color(QPalette::WindowText),
               paper = widget->palette().color(QPalette::Window);
    const QFont font = ui::interfaceFont(metrics::text::secondary);
    painter.setFont(font);
    // A narrow card, as on a phone, gives the padding to the name first.
    const int padding = qBound<int>(
            ui::px(4), (bounds.width() - ui::interfaceTextWidth(text, font)) / 2, ui::px(14));
    const int room = qMax(0, bounds.width() - 2 * padding);
    const auto shown = ui::elideInterfaceText(text, font, room);
    const int width = ui::interfaceTextWidth(shown, font) + 2 * padding;
    const QRect block(bounds.x() + (bounds.width() - width) / 2, bounds.y(), width,
                      bounds.height());
    if (inverted)
        painter.fillRect(block, ink);
    painter.setPen(inverted ? paper : ink);
    // Centre the capitals in the block, not the line box, so the name looks
    // centred in the inverted pill.
    const int capitals = ui::interfaceInkBounds(QStringLiteral("H"), font).height();
    const int baseline = block.top() + (block.height() + capitals) / 2;
    const int ascent = ui::interfaceLineAscent(font);
    ui::drawInterfaceText(painter,
                          QRect(block.left() + padding, baseline - ascent,
                                block.width() - 2 * padding, ui::interfaceLineHeight(font)),
                          shown, Qt::AlignLeft | Qt::AlignTop);
}

// Update and Save as new: an icon and a label centred together, as one
// group, filling with ink while pressed like a toolbar cell.

} // namespace

TextPresetCard::TextPresetCard(QWidget *parent) : ui::Button(parent)
{
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void TextPresetCard::setPreset(const TextPresetView &view, bool isSelected, bool isModified)
{
    // The reader syncs the cards after each settled render. An unchanged
    // card must not repaint: on e-ink each repaint is a screen update.
    if (!action && id == view.id && name == view.name && font.family == view.font.family
        && font.files == view.font.files && font.identity == view.font.identity
        && thickness == view.thickness && axisWeight == view.axisWeight && selected == isSelected
        && modified == isModified && accessibleDescription() == view.detail)
        return;
    action = false;
    id = view.id;
    name = view.name;
    font = view.font;
    thickness = view.thickness;
    axisWeight = view.axisWeight;
    selected = isSelected;
    modified = isModified;
    setObjectName("textPreset_" + view.id);
    setAccessibleName(modified ? strings::get("text_presets.modified_name").arg(name) : name);
    setAccessibleDescription(view.detail);
    update();
}

void TextPresetCard::setAction(ui::ControlIcon glyph, const QString &label)
{
    action = true;
    id.clear();
    icon = glyph;
    name = label;
    selected = modified = false;
    setAccessibleName(label);
    update();
}

void TextPresetCard::setDivider(bool shown)
{
    if (divider == shown)
        return;
    divider = shown;
    update();
}

QSize TextPresetCard::sizeHint() const
{
    return { ui::px(200), cardHeight() };
}

QSize TextPresetCard::minimumSizeHint() const
{
    return { ui::px(96), cardHeight() };
}

void TextPresetCard::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = ui::themeColors(this);
    const bool held = isDown();
    painter.fillRect(rect(), held && action ? colors.pressedPaper : colors.paper);
    if (divider)
        painter.fillRect(width() - metrics::control::border, 0, metrics::control::border, height(),
                         ui::dividerColor(this));
    const bool marked = selected || (held && !action);
    if (marked) {
        // A heavy frame, as the header and footer preset cards draw around their page.
        const int frame = ui::px(5);
        ui::paintEdges(painter, rect().adjusted(0, 0, divider ? -metrics::control::border : 0, 0),
                       ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                       colors.ink, frame);
    }
    const int nameHeight =
            ui::interfaceLineHeight(ui::interfaceFont(metrics::text::secondary)) + ui::px(4);
    const int gap = ui::px(10);
    const int sample = ui::px(60);
    const int top = (height() - sample - gap - nameHeight) / 2;
    const QRect sampleArea(0, top, width(), sample);
    if (action) {
        // The size of the panel tab icons, so the strokes are equally thick.
        const int iconSize = metrics::control::iconSize;
        ui::controlIcon(icon, colors.ink)
                .paint(&painter,
                       QRect((width() - iconSize) / 2, sampleArea.center().y() - iconSize / 2,
                             iconSize, iconSize));
    } else {
        painter.setPen(colors.ink);
        if (!ui::drawFontPreview(painter, sampleArea, QStringLiteral("Aa"), font, ui::px(44),
                                 thickness, false, true, false, axisWeight)) {
            painter.setFont(ui::interfaceFont(sample * 3 / 4));
            ui::drawInterfaceText(painter, sampleArea, QStringLiteral("Aa"), Qt::AlignCenter);
        }
    }
    const auto label = modified ? strings::get("text_presets.modified").arg(name) : name;
    drawPill(painter, this,
             QRect(ui::px(6), sampleArea.bottom() + 1 + gap, width() - ui::px(12), nameHeight),
             label, marked);
}
} // namespace kobalt::reader
