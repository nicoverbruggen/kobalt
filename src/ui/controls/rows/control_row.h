#pragma once
#include <QHBoxLayout>
#include "ui/style/look.h"
#include "ui/style/private_text.h"
#include <functional>

namespace kobalt::ui {
// Caption and controls share a row when both have room. Narrow screens put
// the caption above the controls, preserving the control's usable width.
class ControlRow : public QWidget
{
public:
    explicit ControlRow(QWidget *parent);

    QWidget *caption() const { return captionArea; }

    QHBoxLayout *controls() const { return controlLayout; }

    void setMarkerBand(int height);
    // Gives the caption the gap before the controls as well. The caption's
    // own layout then keeps that gap free, except for a line that may need
    // it, such as a slider's "Currently:" line at 150% text.
    void setCaptionOverhang(bool enabled);
    // The caption's width beside the controls.
    int captionWidth() const;
    // Called when the caption moves above the controls or back beside them.
    std::function<void(bool stacked)> stackedChanged;

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    // Arranges the caption for this width if it is not arranged for it yet.
    // The row's layout calls this before it places the caption and controls,
    // so a row resized while hidden is still arranged for its width.
    void fitWidth(int width);

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    QWidget *captionArea, *controlArea;
    QHBoxLayout *controlLayout;
    int markerBand = 0;
    bool stacked = false, overhang = false;
    static bool stackedAt(int width);
    void arrange(int width);
};

// The row that holds a control, such as a slider from sliderRow(). Hide this
// row, not the control's parent: the parent is only the row's control area,
// so hiding it leaves the caption behind.
ControlRow *controlRowOf(QWidget *control);
} // namespace kobalt::ui
