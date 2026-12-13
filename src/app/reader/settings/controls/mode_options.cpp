#include "mode_options.h"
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
