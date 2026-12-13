#include "radio_list.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/fonts.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"
#include "ui/style/private_text.h"
#include <QResizeEvent>
#include <QtMath>

namespace kobalt::ui {
RadioList::RadioList(QWidget *parent) : QWidget(parent)
{
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

DescribedOption *RadioList::add(const QString &name, const QString &label,
                                const QString &description)
{
    auto *option = new DescribedOption(label, description, this);
    option->setObjectName(name);
    option->setAutoExclusive(true);
    auto look = option->presentation();
    look.indicator = DescribedOption::Indicator::Radio;
    look.horizontalInset = metrics::chrome::inset;
    look.labelPixels = metrics::chrome::labelText;
    look.descriptionPixels = metrics::chrome::descriptionText;
    look.indicatorSize = { metrics::chrome::checkSize, metrics::chrome::checkSize };
    look.minimumRowHeight = minimum;
    look.pressedFill = true;
    look.leadingIndicator = true;
    option->setPresentation(look);
    const int index = rows.size();
    QObject::connect(option, &QCheckBox::clicked, this, [this, index] {
        // A choice can dismiss or reopen its list and replace the callback.
        if (const auto callback = chosen)
            callback(index);
    });
    rows.append(option);
    if (count == 0)
        option->hide();
    else
        arrange();
    updateGeometry();
    return option;
}

void RadioList::setCurrent(int index)
{
    for (int row = 0; row < rows.size(); ++row)
        if (row == index)
            rows[row]->setChecked(true);
    // Auto-exclusive buttons cannot all be unchecked; clear them together.
    if (index < 0 || index >= rows.size()) {
        for (auto *row : rows)
            row->setAutoExclusive(false);
        for (auto *row : rows)
            row->setChecked(false);
        for (auto *row : rows)
            row->setAutoExclusive(true);
    }
}

void RadioList::setMinimumRowHeight(int pixels)
{
    minimum = pixels;
    for (auto *row : rows) {
        auto look = row->presentation();
        look.minimumRowHeight = pixels;
        row->setPresentation(look);
    }
    arrange();
    updateGeometry();
}

void RadioList::setTopDivider(bool shown)
{
    if (topDivider == shown)
        return;
    topDivider = shown;
    arrange();
}

void RadioList::setUniformRows(bool uniform)
{
    uniformRows = uniform;
    arrange();
    updateGeometry();
}

void RadioList::setTwoColumns(bool enabled)
{
    if (twoColumns == enabled)
        return;
    twoColumns = enabled;
    arrange();
    updateGeometry();
}

int RadioList::rowHeight(int index, int width) const
{
    if (index >= 0 && index < leftOut.size() && leftOut[index])
        return 0;
    if (uniformRows || index < 0 || index >= rows.size())
        return rowHeight(width);
    return qMax(minimum, rows[index]->heightForWidth(width));
}

int RadioList::rowHeight(int width) const
{
    int height = minimum;
    for (const auto *row : rows)
        height = qMax(height, row->heightForWidth(width));
    return height;
}

QVector<int> RadioList::rowHeights(int width) const
{
    const int commonHeight = uniformRows ? rowHeight(width) : 0;
    QVector<int> heights(rows.size());
    for (int index = 0; index < rows.size(); ++index)
        if (index >= leftOut.size() || !leftOut[index])
            heights[index] = uniformRows ? commonHeight : rowHeight(index, width);
    return heights;
}

int RadioList::heightForWidth(int width) const
{
    const int last = count < 0 ? int(rows.size()) : qMin(int(rows.size()), first + count);
    if (twoColumns || uniformRows) {
        int visible = 0;
        for (int index = first; index < last; ++index)
            if (index >= leftOut.size() || !leftOut[index])
                ++visible;
        if (visible == 0)
            return 0;
        return twoColumns ? ((visible + 1) / 2) * rowHeight(width / 2) : visible * rowHeight(width);
    }
    int height = 0;
    for (int index = first; index < last; ++index)
        height += rowHeight(index, width);
    return height;
}

QSize RadioList::sizeHint() const
{
    return { width(), heightForWidth(width()) };
}

void RadioList::showRows(int from, int number)
{
    first = qMax(0, from);
    count = number;
    arrange();
    updateGeometry();
}

void RadioList::setLeftOut(int index, bool value)
{
    if (index < 0 || index >= rows.size())
        return;
    leftOut.resize(rows.size());
    if (leftOut[index] == value)
        return;
    leftOut[index] = value;
    arrange();
    updateGeometry();
}

void RadioList::resizeEvent(QResizeEvent *)
{
    arrange();
}

void RadioList::arrange()
{
    int last = count < 0 ? int(rows.size()) : qMin(int(rows.size()), first + count);
    while (last > first && last <= leftOut.size() && leftOut[last - 1])
        --last;
    const int cellWidth = twoColumns ? width() / 2 : width();
    const int uniformHeight = uniformRows || twoColumns ? rowHeight(cellWidth) : 0;
    int top = 0, visible = 0;
    for (int index = 0; index < rows.size(); ++index) {
        auto *row = rows[index];
        const bool shown =
                index >= first && index < last && !(index < leftOut.size() && leftOut[index]);
        if (!shown) {
            row->hide();
            continue;
        }
        const bool right = twoColumns && visible % 2 == 1;
        auto look = row->presentation();
        look.dividers = Edges(Qt::BottomEdge)
                | (topDivider && visible < (twoColumns ? 2 : 1) ? Edges(Qt::TopEdge) : Edges{});
        if (right)
            look.dividers |= Qt::LeftEdge;
        row->setPresentation(look);
        const int height = uniformRows || twoColumns ? uniformHeight : rowHeight(index, width());
        // Replace the minimum measured at the old width before Qt constrains the new geometry.
        row->setMinimumHeight(height);
        const int left = right ? cellWidth : 0;
        const int rightEdge = right || index + 1 == last ? width() : cellWidth;
        row->setGeometry(left, top, rightEdge - left, height);
        row->show();
        if (!twoColumns || right)
            top += height;
        ++visible;
    }
}
} // namespace kobalt::ui
