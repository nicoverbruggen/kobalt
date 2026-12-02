#pragma once

#include <functional>

class QWidget;

namespace kobalt {
namespace standalone {
// Whether this start runs in Standalone Mode. Nickel then opens every book
// itself, and Kobalt is entered from its own navigation tab. The choice is
// read once, because it applies from the start that reads it.
bool enabled();
// The saved choice for the next start, in config.json.
bool saved();
// Saves the choice and restarts the device to apply it.
bool save(bool on);
// What Open Kobalt on the Kobalt tab's panel does, once Kobalt is ready.
void setOpenAction(std::function<void()> action);

// Nickel's MainNavView constructor. The hook adds the Kobalt tab after it.
extern void (*nativeMainNavView)(QWidget *, QWidget *);
// Adds the Kobalt tab before More in Nickel's navigation bar. A tap on it
// shows the Standalone Mode panel; a tap on another tab hides it.
void addTab(QWidget *navigation);
} // namespace standalone
} // namespace kobalt
