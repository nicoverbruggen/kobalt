#pragma once
#include "settings/header_footer_layout.h"
#include "ui/controls/buttons/button.h"
#include <QSize>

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
