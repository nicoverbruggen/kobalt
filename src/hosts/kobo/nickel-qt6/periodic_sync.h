#pragma once
#include <QObject>
#include <functional>

namespace kobalt::nickel_qt6 {
extern bool (*nativePeriodicSyncReady)(const void *);
void holdLibraryWifi(QObject *owner, std::function<bool(quintptr)> holding);
} // namespace kobalt::nickel_qt6

extern "C" bool kobalt_periodic_sync_ready(const void *scheduler);
