#pragma once

namespace kobalt {
// Install once on the GUI thread for the first reader or sleep frame.
void installPageAnimationHook();
} // namespace kobalt
