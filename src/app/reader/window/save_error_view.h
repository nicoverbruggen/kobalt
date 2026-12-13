#pragma once
#include "app/reader_interface.h"
#include "ui/dialogs/choice_modal.h"

namespace kobalt {
class SaveErrorView final : public ui::ChoiceModal
{
public:
    // A failed reading-time save can be retried while the reader stays open.
    explicit SaveErrorView(QWidget *parent);
    enum class Cause { Failed, TimedOut, Settings };
    // A timed-out close can offer to quit once Kobalt has saved its own records.
    SaveErrorView(QWidget *parent, const QString &error, bool retried, Cause cause = Cause::Failed,
                  bool savedLocally = false, ReaderBrand nativeBrand = ReaderBrand::Other);

    QPushButton *quitButton() const { return quit; }

private:
    QPushButton *quit = nullptr;
};
} // namespace kobalt
