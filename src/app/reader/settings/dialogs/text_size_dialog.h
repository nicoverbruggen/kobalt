#pragma once
#include "ui/dialogs/choice_modal.h"
#include <functional>

class QLabel;

namespace kobalt::ui {
class SettingSlider;
}

namespace kobalt::reader {
class TextSizePreview;

// Chooses the interface text size, from 100% to 125% in 5% steps. The value
// above the slider and two sample rows below it follow the slider, at the
// chosen size, without changing the size of the rest of the interface.
// Nothing changes until Apply. Cancel, Escape or a tap outside the card
// closes the dialog and keeps the size the caller passed in.
//
// The dialog does not read or write the setting. The caller passes the
// current size and stores the size that Apply reports.
class TextSizeDialog final : public ui::ChoiceModal
{
public:
    static constexpr int minimumPercent = 100, maximumPercent = 125, stepPercent = 5;

    // Why the platform starts at a larger size, said in a line below the
    // slider: Kobo's Large Print, or a larger system text size.
    enum class DefaultNote { None, LargePrint, SystemTextSize };

    explicit TextSizeDialog(QWidget *parent);
    // Shows the dialog with the slider at `currentPercent`. `defaultPercent`
    // is the size the platform starts at, which `note` explains.
    void open(int currentPercent, int defaultPercent, DefaultNote note);

    // The size on the slider, which Apply would report.
    int value() const;

    std::function<void(int percent)> applied;
    std::function<void()> cancelled;

private:
    void showValue(int percent);
    void finish(bool apply);

    ui::SettingSlider *slider;
    QWidget *less, *more, *noteRow;
    QLabel *readout, *note;
    TextSizePreview *preview;
    int initial = minimumPercent;
};
} // namespace kobalt::reader
