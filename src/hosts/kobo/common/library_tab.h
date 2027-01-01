#pragma once

#include <QString>
#include <functional>

class QWidget;
class QPushButton;

namespace kobalt {
namespace libraryTab {
// Nickel's UI families: Rakuten fonts on current Kobo firmware, Georgia and
// Avenir Next on older firmware, and Bariol alone on Tolino. The stock label
// font tells Tolino apart, because Tolino also ships the Rakuten fonts.
struct SystemFonts
{
    QString serif, sans;
};

SystemFonts systemFonts(const QString &nativeFamily);
// Nickel-style actions in the tab panel and Manage Kobalt.
QPushButton *actionButton(QWidget *parent, const QString &text, const QString &family);

// Whether the firmware has the functions for Nickel's tab and view stack.
bool supported();
// The tab can be requested while Nickel's navigation bar is hidden.
bool requested();
// Whether the Kobalt tab is registered.
bool enabled();
// Hiding the tab must not interrupt dictionary lookup in an open book.
bool allowsLocalLookup();
// The persisted choice in config.json.
bool saved();
// Save on the profile writer and apply successful changes on the GUI thread.
void saveInBackground(bool on, std::function<void(bool)> done);
void saveInBackgroundAt(const QString &path, bool on, std::function<void(bool)> done);
// Loads Kobalt's interface fonts for the panel's logo; false while they cannot load.
void setInterfaceFonts(std::function<bool()> load);
// Watches for completed navigation bars when the Kobalt tab is requested.
void watchNavigation(bool requested, std::function<void()> openLibrary);
} // namespace libraryTab
} // namespace kobalt
