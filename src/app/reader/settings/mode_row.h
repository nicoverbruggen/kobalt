#pragma once
#include <QCheckBox>
#include <QFont>
#include <QVector>
#include <functional>

namespace kobalt::ui {
enum class ControlIcon;
}

namespace kobalt::reader {
// One mode in the Display tab's Modes row, laid out as a Settings row folded
// into a cell: the mode's icon at the top left and a check box at the top
// right, then the name and a short subtitle. Only the check box shows the
// state. A tap anywhere in the cell toggles the mode. It is a check box, so
// tests and screen readers see on and off, with the name as its text.
class ModeCell final : public QCheckBox
{
public:
    ModeCell(const QString &name, const QString &subtitle, ui::ControlIcon icon, QWidget *parent);
    // The room before the icon and the text: the Settings inset in the first
    // cell, less beside a neighbouring cell.
    void setLeadingInset(int inset);
    // Where the check box is drawn.
    QRect checkBoxBounds() const;
    // The height the cell's content needs at this width.
    int heightForWidth(int width) const override;

protected:
    bool hitButton(const QPoint &position) const override;
    void paintEvent(QPaintEvent *) override;

private:
    QString subtitle;
    int icon;
    int leadingInset;
    // Kept between paints: the subtitle's balanced lines at the font and
    // width they were made for.
    QString balancedSubtitle;
    QFont balancedFont;
    int balancedWidth = -1;
    QFont nameFont() const;
    QFont subtitleFont() const;
    int textWidth(int width) const;
    int headHeight() const;
};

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
