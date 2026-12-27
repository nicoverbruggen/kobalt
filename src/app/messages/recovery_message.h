#pragma once
#include "platform/api/reader_host_services.h"
#include "storage/reader_storage.h"
#include "support/strings.h"
#include <QStringList>

namespace kobalt {
inline QString profileProblemTitle(storage::ProfileRecovery::Problem problem)
{
    return strings::get(problem == storage::ProfileRecovery::Problem::Backup
                                ? "opening.backup_failed"
                                : "opening.storage_failed");
}

// Why Kobalt cannot use the profile, for the Library and hosts without one.
inline QString profileProblemMessage(storage::ProfileRecovery::Problem problem)
{
    using Problem = storage::ProfileRecovery::Problem;
    if (problem == Problem::Write)
        return strings::get("error.database_write");
    if (problem == Problem::FreshDatabase)
        return strings::get("error.database_fresh");
    return strings::get(problem == Problem::Backup ? "error.database_backup"
                                                   : "error.profile_storage_failed");
}

// What the reader tells the user after profile preparation reset unusable
// saved data or could not import old reading data.
inline ReaderNotice profileRecoveryNotice(const storage::ProfileRecovery &recovery)
{
    QStringList parts;
    if (recovery.settings)
        parts.append(strings::get("recovery.settings"));
    if (recovery.syncAccount)
        parts.append(strings::get("recovery.sync_account"));
    if (recovery.database)
        parts.append(strings::get("recovery.database"));
    if (recovery.recovered())
        parts.append(strings::get("recovery.backups"));
    if (recovery.importFailed)
        parts.append(strings::get("recovery.import"));
    return { strings::get(recovery.recovered() ? "recovery.title" : "recovery.import_title"),
             parts.join(QStringLiteral("\n\n")), QStringLiteral("recoveryNotice") };
}
} // namespace kobalt
