#pragma once
#include <QCheckBox>
#include <QFont>
#include <QVector>
#include <functional>

namespace kobalt::ui {
enum class ControlIcon;
}

#include "mode_cell.h"
#include "mode_row.h"

namespace kobalt::reader {
// The Display tab's Modes. Each mode has two shapes: a cell in a ModeRow and
// a full-width Settings row below it in the page. A narrow page shows the
// cells, a wider one the rows. The shown shape of a mode carries its object
// name.
class ModeOptions final
{
public:
    explicit ModeOptions(ModeRow *cells) : cells(cells) { }

    void add(const QString &name, ModeCell *cell, QCheckBox *row);
    // The shown shape of the mode that `either` is a shape of.
    QCheckBox *shown(const QCheckBox *either) const;
    // Both shapes of the mode that `either` is a shape of.
    QVector<QCheckBox *> shapes(const QCheckBox *either) const;
    // Shows the shape for a page this wide. Call before the page's height is
    // measured, since the rows are taller than the cells.
    void fitWidth(int width);
    // Called after fitWidth() changes the shape. The new shape has the old
    // one's state.
    std::function<void()> switched;

private:
    static bool cellsFit(int width);

    struct Mode
    {
        QString name;
        ModeCell *cell;
        QCheckBox *row;
    };

    ModeRow *cells;
    QVector<Mode> modes;
    bool cellShape = true;
};
} // namespace kobalt::reader
