#pragma once

#include <functional>

class QWidget;

namespace kobalt {
namespace nickel {
// The Open books in Kobalt choice, shown on the screen outside Standalone Mode.
struct KobaltSettingsBindings
{
    std::function<bool()> automaticOpening;
    std::function<bool(bool)> setAutomaticOpening;
};

// Turns the About row of Nickel's More > Settings list into a Kobalt row. The
// row opens Kobalt's settings screen inside the same Settings dialog. Calling
// it again for the same list only shows the Kobalt name again.
void installKobaltSettings(QWidget *settingsView, const KobaltSettingsBindings &bindings);
} // namespace nickel
} // namespace kobalt
