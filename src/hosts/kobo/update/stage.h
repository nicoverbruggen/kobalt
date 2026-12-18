#pragma once
#include "progress.h"
#include "manifest.h"
#include <QIODevice>

namespace kobalt::update {
// Run in the offline update worker, after Download has verified the complete ZIP.
// Publish the incoming directory only after every selected member has been written.
bool stagePackage(QIODevice &archive, const QString &releases, const Package &release,
                  int installedBuild, QString &error, const Progress &progress = {},
                  const std::function<bool()> &available = {},
                  const std::function<bool(qint64)> &reserve = {});
} // namespace kobalt::update
