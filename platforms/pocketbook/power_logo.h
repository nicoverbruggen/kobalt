#pragma once
#include <QString>

namespace kobalt::pocketbook {
// Use InkView's configuration writer so the firmware checksum stays valid.
bool selectPowerLogo(const QString &backup, bool enabled);
} // namespace kobalt::pocketbook
