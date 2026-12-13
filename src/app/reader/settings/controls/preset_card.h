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
// A preset as a miniature page with its name below. A selected card has a
// heavy border and an inverted name; the card itself stays paper, so choosing
// a preset does not flash the whole panel.
class PresetCard final : public ui::Button
{
public:
    PresetCard(headerfooter::Preset preset, QWidget *parent);

    headerfooter::Preset preset() const { return value; }

    void setLayout(const headerfooter::Layout &layout);
    void setDivider(bool shown);
    // A modified Custom layout shows a star after its name.
    void setModified(bool value);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    headerfooter::Preset value;
    headerfooter::Layout miniature;
    bool divider = false, modified = false;
};
} // namespace kobalt::reader
