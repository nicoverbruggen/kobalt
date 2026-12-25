#pragma once
#include <QJsonObject>
#include <QString>

namespace kobalt {
struct ReaderHostServices;

namespace scenario {
// A KOSync server inside the process, for the device checks. It answers the
// requests of one account from memory and opens no socket, so a check needs no
// network and no real account. Only evaluation builds and tests contain it.
// All functions belong to the GUI thread.
//
// Actions of the `sync_server` step:
// - "start" forgets the earlier progress and answers the books opened later.
// - "other-device" makes the saved progress come from another reader.
// - "stop" returns the books opened later to the host's own network.
// Returns why an action failed, or an empty string.
QString controlSyncServer(const QString &action);
// While the server runs: `uploads`, `refused` sign-ins, `percentage` and
// `device` of the saved progress.
QJsonObject syncServerState();
// Each host calls this with the services of a book that it opens.
void useSyncServer(ReaderHostServices &services);
} // namespace scenario
} // namespace kobalt
