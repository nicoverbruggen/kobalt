#pragma once
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/panel.h"
#include "reading/header_footer.h"
#include "app/reader/views/reading_page.h"
#include <QVector>
#include <array>
#include <functional>

namespace kobalt::ui {
class DescribedOption;
class ListHeader;
class RadioList;
class PagerBar;
class ModalOverlay;
} // namespace kobalt::ui
class QLabel;
class QVBoxLayout;

namespace kobalt::reader {
using SlotContents = std::array<headerfooter::Content, headerfooter::slotCount>;

// The six slots as the header and footer draw them on a short page: header
// text at the top edge, footer text at the bottom edge above the progress bar,
// and placeholder lines between them. The preset page shows it read-only; Custom taps a slot
// to choose what goes in it. Each slot is a button for input and accessibility.
class SlotMap final : public QWidget
{
public:
    SlotMap(QWidget *parent, bool editable);
    void setSlots(const headerfooter::Layout &layout, const SlotContents &contents);
    void setBodyLayout(const ReadingPage::ReflowLayout &body);
    // The bar's fill and chapter ticks follow the book, as on the page.
    void setProgress(qreal fraction, const QVector<double> &ticks);
    void updateBattery(const headerfooter::Values &values);
    QPushButton *cell(int slot) const;
    std::function<void(int)> chosen;
    QSize sizeHint() const override;

    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    class Cell;
    void setSlot(int slot, const headerfooter::Content &content);
    void updateSlotAppearance();
    std::array<Cell *, headerfooter::slotCount> cells{};
    headerfooter::Layout layout;
    ReadingPage::ReflowLayout bodyLayout;
    qreal progress = 0;
    QVector<double> ticks;
};
} // namespace kobalt::reader
