#pragma once
#include <QString>

namespace kobalt::pocketbook {
// Use InkView's configuration writer so the firmware checksum stays valid.
bool restorePowerLogo(const QString &backup);
} // namespace kobalt::pocketbook
