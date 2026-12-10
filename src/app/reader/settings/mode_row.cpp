#include "mode_row.h"
#include "support/qt_compat.h"
#include "ui/controls/icons.h"
#include "ui/controls/options.h"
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

ModeRow::ModeRow(QWidget *parent) : QWidget(parent)
{
    // The height follows the width, as the Settings rows' does. The page's
    // stretch, not the row, takes spare height.
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void ModeRow::add(ModeCell *cell)
{
    cell->setParent(this);
    // The first cell starts at the Settings inset, as the rows below do.
    cell->setLeadingInset(cells.isEmpty() ? int(metrics::chrome::inset)
                                          : int(metrics::settings::modeCellSide));
    cells.append(cell);
    placeCells();
    updateGeometry();
}

int ModeRow::heightForWidth(int width) const
{
    const int rule = metrics::control::border;
    const int count = qMax(1, int(cells.size()));
    const int cellWidth = (width - (count - 1) * rule) / count;
    int height = 0;
    for (const auto *cell : cells)
        height = qMax(height, cell->heightForWidth(cellWidth));
    return height + rule;
}

QSize ModeRow::sizeHint() const
{
    // The layout asks heightForWidth for the height at its width. Until the
    // row has that width, the page's width stands in for it: a new widget is
    // 100 pixels wide, which would wrap every subtitle and hint far too tall.
    const int width = testAttribute(Qt::WA_Resized) || !parentWidget() ? this->width()
                                                                       : parentWidget()->width();
    return { 0, heightForWidth(width) };
}

QSize ModeRow::minimumSizeHint() const
{
    return { 0, 0 };
}

void ModeRow::placeCells()
{
    if (cells.isEmpty())
        return;
    // Every cell takes the row's height, so a subtitle that wraps keeps the
    // row even. The rules fill the gaps between the cells and the strip below.
    const int rule = metrics::control::border;
    const int count = cells.size();
    const int room = width() - (count - 1) * rule;
    int left = 0;
    for (int i = 0; i < count; ++i) {
        const int right = room * (i + 1) / count + i * rule;
        const QRect bounds(left, 0, right - left, height() - rule);
        if (cells[i]->geometry() != bounds)
            cells[i]->setGeometry(bounds);
        left = right + rule;
    }
}

void ModeRow::resizeEvent(QResizeEvent *)
{
    placeCells();
}

void ModeRow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), ui::dividerColor(this));
}

bool ModeOptions::cellsFit(int width)
{
    return width <= metrics::settings::modeCellsWidth;
}

void ModeOptions::add(const QString &name, ModeCell *cell, QCheckBox *row)
{
    cells->add(cell);
    row->setVisible(!cellShape);
    (cellShape ? static_cast<QCheckBox *>(cell) : row)->setObjectName(name);
    modes.append({ name, cell, row });
}

QCheckBox *ModeOptions::shown(const QCheckBox *either) const
{
    for (const auto &mode : modes)
        if (mode.cell == either || mode.row == either)
            return cellShape ? static_cast<QCheckBox *>(mode.cell) : mode.row;
    return nullptr;
}

QVector<QCheckBox *> ModeOptions::shapes(const QCheckBox *either) const
{
    for (const auto &mode : modes)
        if (mode.cell == either || mode.row == either)
            return { mode.cell, mode.row };
    return {};
}

void ModeOptions::fitWidth(int width)
{
    const bool fit = cellsFit(width);
    if (fit == cellShape)
        return;
    cellShape = fit;
    // The new shape takes the state and the name of the old one, so the
    // reader, tests and screen readers find one control per mode.
    for (const auto &mode : modes) {
        QCheckBox *from = fit ? mode.row : static_cast<QCheckBox *>(mode.cell);
        QCheckBox *to = fit ? static_cast<QCheckBox *>(mode.cell) : mode.row;
        const qt::SignalBlocker blocker(to);
        to->setChecked(from->isChecked());
        to->setEnabled(from->isEnabled());
        from->setObjectName(QString());
        to->setObjectName(mode.name);
        mode.row->setVisible(!fit);
    }
    cells->setVisible(fit);
    if (switched)
        switched();
}
} // namespace kobalt::reader
