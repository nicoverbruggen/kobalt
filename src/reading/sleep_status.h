#pragma once

#include "model/sleep_settings.h"

namespace kobalt::sleep {
// Choose a visible status other than the one shown last time.
Design pickStatus(Design previous);
} // namespace kobalt::sleep
