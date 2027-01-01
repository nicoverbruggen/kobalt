#pragma once

#include <functional>

class QWidget;

namespace kobalt {
namespace library {
class TransferDialog;
}

namespace nickel {
// Read the current choices each time Manage Kobalt opens.
struct KobaltSettingsBindings
{
    std::function<bool()> automaticOpening;
    std::function<void(bool, std::function<void(bool)>)> setAutomaticOpening;
    std::function<bool()> showKobaltLibrary;
    std::function<void(bool, std::function<void(bool)>)> setShowKobaltLibrary;
    std::function<bool()> systemGrayscale;
    std::function<bool()> grayscaleConfirmed;
    std::function<void(bool, std::function<void(bool)>)> setSystemGrayscale;
    std::function<bool()> transferAvailable;
    std::function<library::TransferDialog *(QWidget *)> transferBooks;
};

// Turns the About row of Nickel's More > Settings list into a Kobalt row. The
// row opens Kobalt's settings screen inside the same Settings dialog. Calling
// it again for the same list only shows the Kobalt name again.
void installKobaltSettings(QWidget *settingsView, const KobaltSettingsBindings &bindings);
} // namespace nickel
} // namespace kobalt
