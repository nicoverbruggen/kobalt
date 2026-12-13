#include "mode_row.h"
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
} // namespace kobalt::reader
