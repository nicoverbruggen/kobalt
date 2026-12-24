#pragma once
#include "platform/api/reader_host_services.h"
#include "storage/reader_storage.h"
#include "support/strings.h"
#include <QStringList>

namespace kobalt {
// Why Kobalt cannot use the profile, for the Library and hosts without one.
inline QString profileProblemMessage(storage::ProfileRecovery::Problem problem)
{
    using Problem = storage::ProfileRecovery::Problem;
    return strings::get(problem == Problem::Damaged         ? "error.database_damaged"
                                : problem == Problem::Space ? "error.database_space"
                                                            : "error.profile_storage_failed");
}

// What the reader tells the user after profile preparation reset unusable
// saved data or could not import old reading data. `folder` is the backups
// folder as the user can find it.
inline ReaderNotice profileRecoveryNotice(const storage::ProfileRecovery &recovery,
                                          const QString &folder)
{
    QStringList parts;
    if (recovery.settings)
        parts.append(strings::get("recovery.settings"));
    if (recovery.syncAccount)
        parts.append(strings::get("recovery.sync_account"));
    if (recovery.database)
        parts.append(strings::get("recovery.database"));
    if (recovery.recovered())
        parts.append(strings::get("recovery.backups").arg(folder));
    if (recovery.importFailed)
        parts.append(strings::get("recovery.import"));
    return { strings::get(recovery.recovered() ? "recovery.title" : "recovery.import_title"),
             parts.join(QStringLiteral("\n\n")), QStringLiteral("recoveryNotice") };
}
} // namespace kobalt
