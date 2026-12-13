#include "mode_cell.h"
#include "support/qt_compat.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/check_box_paint.h"
#include "ui/controls/text.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QPainter>
#include <QResizeEvent>

namespace kobalt::reader {
namespace metrics = ui::metrics;

ModeCell::ModeCell(const QString &name, const QString &subtitle, ui::ControlIcon icon,
                   QWidget *parent)
    : QCheckBox(name, parent),
      subtitle(subtitle),
      icon(int(icon)),
      leadingInset(metrics::settings::modeCellSide)
{
    setAccessibleDescription(subtitle);
}

void ModeCell::setLeadingInset(int inset)
{
    if (leadingInset == inset)
        return;
    leadingInset = inset;
    balancedWidth = -1;
    updateGeometry();
    update();
}

QFont ModeCell::nameFont() const
{
    QFont result = font();
    result.setPixelSize(metrics::chrome::labelText);
    result.setWeight(QFont::Normal);
    result.setItalic(false);
    return result;
}

QFont ModeCell::subtitleFont() const
{
    QFont result = nameFont();
    result.setPixelSize(metrics::chrome::descriptionText);
    return result;
}

int ModeCell::textWidth(int width) const
{
    return qMax(1, width - leadingInset - int(metrics::settings::modeCellEnd));
}

int ModeCell::headHeight() const
{
    return qMax(int(metrics::chrome::cellIcon), int(metrics::settings::modeCheck));
}

QRect ModeCell::checkBoxBounds() const
{
    const int size = metrics::settings::modeCheck;
    return { width() - int(metrics::settings::modeCellEnd) - size,
             metrics::settings::modeCellTop + (headHeight() - size) / 2, size, size };
}

int ModeCell::heightForWidth(int width) const
{
    // Before polishing, font() is the host's font, which wraps differently.
    ensurePolished();
    return 2 * metrics::settings::modeCellTop + headHeight() + ui::interfaceLineHeight(nameFont())
            + ui::wrappedInterfaceTextHeight(subtitle, subtitleFont(), textWidth(width));
}

bool ModeCell::hitButton(const QPoint &position) const
{
    return rect().contains(position);
}

void ModeCell::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = ui::themeColors(this);
    // A disabled cell paints all of its contents in the disabled label ink.
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    // The pressed gray of the Settings rows.
    painter.fillRect(rect(), isEnabled() && isDown() ? colors.pressedPaper : paper);
    painter.setRenderHint(QPainter::Antialiasing);
    const int top = metrics::settings::modeCellTop, head = headHeight();
    const int size = metrics::chrome::cellIcon;
    ui::controlIcon(ui::ControlIcon(icon), ink)
            .paint(&painter, QRect(leadingInset, top + (head - size) / 2, size, size));
    ui::paintCheckBox(painter, checkBoxBounds(), isChecked(), ink, paper);
    const int width = textWidth(this->width());
    const auto name = nameFont();
    const QRect nameLine(leadingInset, top + head, width, ui::interfaceLineHeight(name));
    painter.setPen(ink);
    painter.setFont(name);
    ui::drawInterfaceText(painter, nameLine, ui::elideInterfaceText(text(), name, width),
                          Qt::AlignLeft | Qt::AlignVCenter);
    const auto font = subtitleFont();
    painter.setFont(font);
    painter.setPen(isEnabled() ? colors.secondaryInk : ink);
    if (width != balancedWidth || font != balancedFont) {
        balancedSubtitle = ui::balancedInterfaceText(subtitle, font, width);
        balancedFont = font;
        balancedWidth = width;
    }
    const int subtitleTop = nameLine.bottom() + 1;
    ui::drawWrappedInterfaceText(painter,
                                 QRect(leadingInset, subtitleTop, width, height() - subtitleTop),
                                 balancedSubtitle, Qt::AlignLeft | Qt::AlignTop);
}
} // namespace kobalt::reader
