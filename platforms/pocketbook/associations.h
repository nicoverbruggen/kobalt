#pragma once
#include <QString>

namespace kobalt::pocketbook {
// The installer records the original default for each extension before it
// registers Kobalt. Only update user overrides; per-book handlers are separate.
bool defaultForEpub(const QString &extensionsPath);
bool setDefaultForEpub(const QString &extensionsPath, const QString &recordPath, bool enabled);
} // namespace kobalt::pocketbook
