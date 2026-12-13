#pragma once
#include "reading/swipe_limits.h"
#include "ui/dialogs/choice_modal.h"
#include <QPointer>
#include <functional>

class QPushButton;
class QVBoxLayout;

namespace kobalt::ui {
class RangeSlider;
}

namespace kobalt::reader {
// Sets the lowest and highest level that one edge swipe reaches, for
// brightness and, on hardware with a warmth light, for warmth. See
// reading/swipe_limits.h. Each light has a slider with two handles and,
// below it, the two values. A tap on a value opens the page keypad to type
// it. There are no minus and plus buttons: with two handles, it would be
// unclear which one they move.
//
// Nothing changes until Apply. Cancel, Escape or a tap outside the card
// closes the dialog and keeps the limits the caller passed in. The dialog
// does not read or write settings.
class SwipeLimitsDialog final : public ui::ChoiceModal
{
public:
    using Limits = swipeLimits::Limits;

    // Without `warmth`, the dialog shows brightness only.
    SwipeLimitsDialog(QWidget *parent, bool warmth);

    // The keypad is a sibling pop-up. It goes with the dialog.
    ~SwipeLimitsDialog() override { delete keypad.data(); }

    void open(const Limits &limits);
    Limits value() const;

    std::function<void(const Limits &)> applied;
    std::function<void()> cancelled;
    // Themes the keypad pop-up before it shows, as the reader does for
    // every new widget.
    std::function<void(QWidget *)> prepareKeypad;

    // The open keypad pop-up, for the reader's list of pop-ups.
    ui::ChoiceModal *keypadDialog() const { return keypad; }

private:
    enum class End { Low, High };

    struct Channel
    {
        ui::RangeSlider *slider = nullptr;
        QPushButton *low = nullptr, *high = nullptr;
        QString name;
    };

    void addChannel(Channel &channel, QWidget *parent, QVBoxLayout *rows, const char *name,
                    const QString &title);
    void showValues();
    void openKeypad(Channel &channel, End end);
    void closeKeypad();
    void finish(bool apply);

    Channel brightness, warmth;
    QPointer<ui::ChoiceModal> keypad;
    Limits initial;
};
} // namespace kobalt::reader
