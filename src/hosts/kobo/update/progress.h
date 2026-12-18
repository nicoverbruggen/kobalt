#pragma once
#include <QtGlobal>
#include <functional>

namespace kobalt::update {
enum class Phase { Storage, Download, Verify, Unpack, Backup, Install };
using Progress = std::function<void(Phase, qint64 completed, qint64 total)>;
} // namespace kobalt::update
