#pragma once
#include <QString>

namespace kobalt::platform {
// Hosts with an independent sync worker arbitrate its access to the account.
// Each successful acquisition needs one release, including cancelled requests.
bool beginForegroundSync();
void endForegroundSync();
qint64 backgroundSyncTimestamp(const QString &identity);
} // namespace kobalt::platform
