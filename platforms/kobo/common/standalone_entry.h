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

// Whether this firmware can run Standalone Mode: it has the functions that
// show Kobalt's pages in Nickel's view stack.
bool supported();
// Whether this start runs in Standalone Mode. Nickel then opens every book
// itself, and Kobalt is entered from its own navigation tab. The choice is
// read once, because it applies from the start that reads it.
bool enabled();
// The saved choice for the next start, in config.json.
bool saved();
// Saves the choice and restarts the device to apply it. For Nickel's Manage
// Kobalt screen, where no book is open.
bool save(bool on);
// The same for an open reader: the write runs on a worker, and `done` gets the
// result on the main thread, after the restart has started.
void saveInBackground(bool on, std::function<void(bool)> done);
// Loads Kobalt's interface fonts for the panel's logo; false while they cannot load.
void setInterfaceFonts(std::function<bool()> load);
// What Open Library on the Kobalt tab's panel does, once Kobalt is ready.
void setOpenAction(std::function<void()> action);

// Nickel's MainNavView constructor. The hook adds the Kobalt tab after it.
extern void (*nativeMainNavView)(QWidget *, QWidget *);
// Adds the Kobalt tab before More in Nickel's navigation bar. A tap on it
// shows the Standalone Mode panel; a tap on another tab hides it.
void addTab(QWidget *navigation);
} // namespace standalone
} // namespace kobalt
