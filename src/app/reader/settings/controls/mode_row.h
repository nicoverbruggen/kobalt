#pragma once
#include <QCheckBox>
#include <QFont>
#include <QVector>
#include <functional>

namespace kobalt::ui {
enum class ControlIcon;
}

#include "mode_cell.h"

namespace kobalt::reader {
// Modes side by side, edge to edge, with equal widths and heights. The
// Settings divider rule runs between them and under the row.
class ModeRow final : public QWidget
{
public:
    explicit ModeRow(QWidget *parent);
    void add(ModeCell *cell);

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    QVector<ModeCell *> cells;
    void placeCells();
};
} // namespace kobalt::reader
