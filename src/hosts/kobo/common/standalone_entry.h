#pragma once

#include <QString>
#include <functional>

class QWidget;

namespace kobalt {
namespace standalone {
// Nickel's UI families: Rakuten fonts on current Kobo firmware, Georgia and
// Avenir Next on older firmware, and Bariol alone on Tolino. The stock label
// font tells Tolino apart, because Tolino also ships the Rakuten fonts.
struct SystemFonts
{
    QString serif, sans;
};

SystemFonts systemFonts(const QString &nativeFamily);

// Whether the firmware has the functions for Nickel's tab and view stack.
bool supported();
// Whether this start requested Standalone Mode on supported firmware.
bool requested();
// Whether the Kobalt tab is registered. Until then, Nickel's books can
// still open in Kobalt.
bool enabled();
// The saved choice for the next start, in config.json.
bool saved();
// Saves the choice and restarts the device to apply it. For Nickel's Manage
// Kobalt screen, where no book is open.
bool save(bool on);
// The same for an open reader: the write runs on a worker, and `done` gets the
// result on the main thread after restart acceptance or the rollback attempt.
void saveInBackground(bool on, std::function<void(bool)> done);
void saveInBackgroundAt(const QString &path, bool on, std::function<void(bool)> done);
// Loads Kobalt's interface fonts for the panel's logo; false while they cannot load.
void setInterfaceFonts(std::function<bool()> load);
// Watches for completed navigation bars when Standalone Mode is requested.
void watchNavigation(bool requested, std::function<void()> openLibrary);
} // namespace standalone
} // namespace kobalt
