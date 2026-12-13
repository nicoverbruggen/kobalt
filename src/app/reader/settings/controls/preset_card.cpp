#include "ui/controls/buttons/button.h"
#include "preset_card.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"

#include <QPainter>
#include <QResizeEvent>
#include <QtMath>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;
using headerfooter::Content;
using headerfooter::Field;
using headerfooter::Layout;
using headerfooter::Preset;
using ui::px;

namespace {
// How much of a miniature's width a field takes, as a short or long dash.
int dashWidth(Field field)
{
    switch (field) {
    case Field::Nothing:
        return 0;
    case Field::BookTitle:
    case Field::Author:
    case Field::Chapter:
    case Field::ChapterAndPage:
    case Field::TitleAndPage:
        return headerFooterMetrics::longDash;
    default:
        return headerFooterMetrics::shortDash;
    }
}
} // namespace

PresetCard::PresetCard(Preset preset, QWidget *parent)
    : ui::Button(parent), value(preset), miniature(headerfooter::presetLayout(preset))
{
    setObjectName("headerFooterPreset_" + headerfooter::presetValue(preset));
    setCheckable(true);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName(headerfooter::presetLabel(preset));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void PresetCard::setLayout(const Layout &layout)
{
    if (miniature == layout)
        return;
    miniature = layout;
    update();
}

void PresetCard::setDivider(bool shown)
{
    if (divider == shown)
        return;
    divider = shown;
    update();
}

void PresetCard::setModified(bool value)
{
    if (modified == value)
        return;
    modified = value;
    setAccessibleName(modified ? strings::get("header_footer.preset.modified_name")
                                         .arg(headerfooter::presetLabel(this->value))
                               : headerfooter::presetLabel(this->value));
    update();
}

QSize PresetCard::sizeHint() const
{
    const int pageHeight = int(headerFooterMetrics::miniatureWidth) * 4 / 3;
    return { int(headerFooterMetrics::miniatureWidth),
             headerFooterMetrics::miniatureTop + pageHeight + headerFooterMetrics::nameGap
                     + headerFooterMetrics::nameHeight };
}

QSize PresetCard::minimumSizeHint() const
{
    return { int(headerFooterMetrics::shortDash) * 4, sizeHint().height() };
}

void PresetCard::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int namePadding = qMin(int(headerFooterMetrics::namePadding), qMax(1, width() / 16));
    const auto ink = palette().color(QPalette::WindowText),
               paper = palette().color(QPalette::Window);
    // A held card already looks selected, so the press shows where the choice lands.
    const bool selected = isChecked() || isDown();
    painter.fillRect(rect(), paper);
    if (divider)
        painter.fillRect(width() - metrics::control::border, headerFooterMetrics::miniatureTop,
                         metrics::control::border, height() - headerFooterMetrics::miniatureTop,
                         ui::dividerColor(this));
    // The six-inch sheet can shorten the cards to fit its controls. Keep the
    // name visible by shrinking the page in both dimensions.
    const int pageRoom =
            qMax(0,
                 height() - headerFooterMetrics::miniatureTop - headerFooterMetrics::nameGap
                         - headerFooterMetrics::nameHeight);
    const int pageWidth =
            qMax(0,
                 qMin(qMin(int(headerFooterMetrics::miniatureWidth), width() - 2 * namePadding),
                      pageRoom * 3 / 4));
    const int pageHeight = pageWidth * 4 / 3;
    const QRect page((width() - pageWidth) / 2, headerFooterMetrics::miniatureTop, pageWidth,
                     pageHeight);
    const int edge =
            selected ? int(headerFooterMetrics::selectedBorder) : int(metrics::control::border);
    ui::paintEdges(painter, page,
                   ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                   selected ? ink : ui::dividerColor(this), edge);
    const int inset = pageWidth / 10;
    const int top = page.y() + edge + pageHeight / 18,
              bottom = page.bottom() - edge - pageHeight / 14;
    // Each slot is a dash where the strip would show it.
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const bool footer = headerfooter::footerSlot(slot);
        if (!(footer ? miniature.footerEnabled : miniature.headerEnabled))
            continue;
        const int dash = qMin(dashWidth(miniature.slotFields[slot]), pageWidth / 3 - inset / 2);
        if (!dash)
            continue;
        const int column = slot % 3;
        const int x = column == 0 ? page.x() + inset
                : column == 1     ? page.x() + (pageWidth - dash) / 2
                                  : page.right() + 1 - inset - dash;
        painter.fillRect(x, (footer ? bottom : top) - headerFooterMetrics::dashHeight / 2, dash,
                         headerFooterMetrics::dashHeight, ink);
    }
    const auto lines = ui::sectionColor(this);
    const int lineTop = top + pageHeight / 9, lineGap = pageHeight / 11;
    for (int line = 0; line < 6; ++line)
        painter.fillRect(page.x() + inset, lineTop + line * lineGap,
                         line == 5 ? (pageWidth - 2 * inset) / 2 : pageWidth - 2 * inset,
                         metrics::control::border, lines);
    if (miniature.progressBar)
        painter.fillRect(page.x() + edge,
                         miniature.progressBarTop
                                 ? page.y() + edge
                                 : page.bottom() + 1 - edge - headerFooterMetrics::dashHeight / 2,
                         pageWidth / 12, headerFooterMetrics::dashHeight / 2, ink);
    const QFont label = ui::interfaceFont(metrics::text::secondary);
    painter.setFont(label);
    auto name = modified
            ? strings::get("header_footer.preset.modified").arg(headerfooter::presetLabel(value))
            : headerfooter::presetLabel(value);
    const int room = qMax(0, width() - 2 * namePadding);
    if (ui::interfaceTextWidth(name, label) > room)
        name = ui::elideInterfaceText(name, label, room);
    const int textWidth = ui::interfaceTextWidth(name, label);
    const int nameWidth = textWidth + 2 * namePadding;
    const QRect block((width() - nameWidth) / 2, page.bottom() + 1 + headerFooterMetrics::nameGap,
                      nameWidth, headerFooterMetrics::nameHeight);
    if (selected)
        painter.fillRect(block, ink);
    painter.setPen(selected ? paper : ink);
    const QRect text(block.x() + namePadding, block.y(), textWidth, block.height());
    ui::drawInterfaceText(painter, text, name, Qt::AlignLeft | Qt::AlignVCenter);
}
} // namespace kobalt::reader
