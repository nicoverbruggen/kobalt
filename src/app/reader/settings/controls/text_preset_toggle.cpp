#include "ui/controls/buttons/button.h"
#include "text_preset_toggle.h"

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

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;

TextPresetToggle::TextPresetToggle(QWidget *parent) : ui::Button(parent)
{
    setObjectName("textPresetToggle");
    setFocusPolicy(Qt::NoFocus);
    // The shared button style sets a minimum height taller than the band.
    ui::setLook(this, ui::Look().unedged().padded(0).minimumHeight(0));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

void TextPresetToggle::setState(const QString &text, bool expanded)
{
    if (label == text && open == expanded)
        return;
    label = text;
    open = expanded;
    setAccessibleName(strings::get(open ? "text_presets.hide" : "text_presets.show"));
    setAccessibleDescription(label);
    updateGeometry();
    update();
}

QSize TextPresetToggle::sizeHint() const
{
    const QFont font = ui::captionFont(chrome::captionText);
    const int text = ui::interfaceTextWidth(label.toUpper(), font);
    const int width = 2 * chrome::inset + text + ui::px(16) + chrome::selectorIcon;
    return { qMax<int>(chrome::cellWidth, width), int(metrics::list::headerHeight) };
}

void TextPresetToggle::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = ui::themeColors(this);
    const bool pressed = isDown();
    painter.fillRect(rect(), pressed ? colors.ink : ui::sectionColor(this));
    const int rule = metrics::control::border;
    // A full-height rule on the left, and the band's divider along the bottom.
    // The band's colour: a button's own palette draws dividers paler.
    const auto divider = ui::dividerColor(parentWidget() ? parentWidget() : this);
    painter.fillRect(0, 0, rule, height(), divider);
    painter.fillRect(0, height() - rule, width(), rule, divider);
    const auto color = pressed ? colors.paper : colors.ink;
    const QFont font = ui::captionFont(chrome::captionText);
    painter.setFont(font);
    painter.setPen(color);
    // A changed preset's star is set apart and raised, as a mark, not a letter.
    auto name = label.toUpper();
    const bool starred = name.endsWith(QLatin1Char('*'));
    if (starred)
        name.chop(1);
    const QString star = starred ? QStringLiteral("*") : QString();
    const int starWidth = starred ? ui::interfaceTextWidth(star, font) : 0;
    const int icon = chrome::selectorIcon;
    const int gap = ui::px(16);
    const int room = qMax(0, width() - 2 * chrome::inset - gap - icon - starWidth);
    const auto shown = ui::elideInterfaceText(name, font, room);
    const int textWidth = ui::interfaceTextWidth(shown, font);
    const int left = (width() - textWidth - starWidth - gap - icon) / 2;
    const int body = height() - rule;
    const int capitals = ui::interfaceInkBounds(QStringLiteral("H"), font).height();
    // Draw the value as the heading draws its caption: the same function, a
    // box of the same height and vertical centring, so both share a baseline.
    QRect box(left, 0, textWidth + 2, body);
    if (const auto *header = dynamic_cast<const ui::ListHeader *>(parentWidget())) {
        const auto *caption = header->leftLabel();
        const auto area = caption->contentsRect();
        box = QRect(left, caption->y() + area.top() - y(), textWidth + 2, area.height());
        painter.setFont(caption->font());
    }
    ui::drawInterfaceText(painter, box, shown, Qt::AlignLeft | Qt::AlignVCenter);
    if (starred)
        ui::drawInterfaceText(
                painter,
                QRect(left + textWidth, box.top() - capitals / 3, starWidth + 2, box.height()),
                star, Qt::AlignLeft | Qt::AlignVCenter);
    const auto glyph = open ? ui::ControlIcon::Down : ui::ControlIcon::Up;
    ui::controlIcon(glyph, color)
            .paint(&painter,
                   QRect(left + textWidth + starWidth + gap,
                         (body - icon) / 2 + ui::iconInkOffset(glyph, icon), icon, icon));
}
} // namespace kobalt::reader
