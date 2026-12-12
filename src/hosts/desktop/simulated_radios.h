#pragma once
#include "platform/api/reader_host_services.h"

namespace kobalt {
// Adds pretend Wi-Fi and Bluetooth to desktop services, so the Connections
// sheet can be tried and tested without a Kobo. The Debug tab chooses which
// Kobo it behaves like. It starts with no radio control, so screens look the
// same as without it until a host is chosen.
void addSimulatedRadios(ReaderHardware &hardware, ReaderDevelopment &diagnostics);
} // namespace kobalt
