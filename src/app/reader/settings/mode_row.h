#pragma once
#include <QCheckBox>
#include <QFont>
#include <QPair>
#include <QVector>

class QLabel;

namespace kobalt::ui {
enum class ControlIcon;
}

namespace kobalt::reader {
// One mode in the Display tab's Modes row: a large icon over the mode's name
// and a one-line subtitle, all centred. When the mode is on, the icon takes
// its filled form and a round tick badge sits on its top-right corner. A tap
// anywhere in the cell toggles the mode. It is a check box, so tests and
// screen readers see on and off, with the name as its text.
class ModeCell final : public QCheckBox
{
public:
    ModeCell(const QString &name, const QString &subtitle, ui::ControlIcon icon,
             ui::ControlIcon filledIcon, QWidget *parent);
    // A badge, such as Zen Mode's, takes the place of the painted name.
    void setTitleLabel(QLabel *label);
    // Paints the name as Bold Mode sets book text: the start of each word bold.
    void setBoldReadingTitle(bool enabled);
    // The icon on show: the filled form while the mode is on.
    ui::ControlIcon shownIcon() const;

    bool badgeShown() const { return isChecked(); }

    // The height the cell's content needs at this width.
    int heightForWidth(int width) const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;
    bool hitButton(const QPoint &position) const override;
    void paintEvent(QPaintEvent *) override;

private:
    QString subtitle;
    int icon, filledIcon;
    QLabel *titleLabel = nullptr;
    // Kept between paints: Bold Mode's bold ranges and the subtitle's
    // balanced lines at the font and width they were made for.
    QVector<QPair<int, int>> titleBold;
    QString balancedSubtitle;
    QFont balancedFont;
    int balancedWidth = -1;
    QFont nameFont() const;
    QFont subtitleFont() const;
    int textWidth(int width) const;
    int nameHeight() const;
    void placeTitleLabel();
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
} // namespace kobalt::reader
