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
// One slot's choices, from Nothing to Time left in book, each with what it
// would show now. It fills the reading area like Chapters. A choice applies
// and returns to Header and footer; the close cell returns without one.
// Fields that do not fit go to further pages, with the Chapters pager at the
// bottom. The wrench opens the selected slot's display options.
class FieldChooser final : public ui::Panel
{
public:
    explicit FieldChooser(QWidget *parent);
    void open(int slot, headerfooter::Field current, const headerfooter::Values &values,
              headerfooter::SlotOptions options, int textPixels = 0);
    void updateBattery(const headerfooter::Values &values, int textPixels);

    int slot() const { return currentSlot; }

    // Debug mode: the list also offers the performance fields. Without it
    // the list shows one only when the slot has it. Applies at open().
    bool debug = false;

    std::function<void(headerfooter::Field)> selected;
    std::function<void(headerfooter::SlotOptions)> optionsChanged;
    std::function<void()> done;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    class SlotOptionsPreview;
    QLabel *title;
    ui::ListHeader *heading;
    ui::PagerBar *pager;
    ui::RadioList *list;
    QPushButton *finish;
    QPushButton *optionsButton;
    ui::ModalOverlay *optionsPopup;
    SlotOptionsPreview *optionsPreview;
    ui::DescribedOption *uppercase;
    ui::DescribedOption *alignToMargin;
    ui::DescribedOption *greyscale;
    headerfooter::SlotOptions slotOptions;
    headerfooter::Field currentField = headerfooter::Field::Nothing;
    // The row of the slot's field until the page that holds it is chosen.
    int currentSlot = -1, page = 0, openRow = -1;
    // The first row of each page.
    QVector<int> pageStarts() const;
    void arrange();
    int barHeight() const;
};
} // namespace kobalt::reader
