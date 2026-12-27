#pragma once
#include "progress.h"
#include "platform/api/update_channel.h"
#include <QString>
#include <functional>

namespace kobalt::update {
bool hasUpdateApi();
bool hasTrialApi();
enum class Operation {
    Check,
    Update,
    Prepare,
    VerifyRestart,
    Start,
    Accept,
    Recover,
    Uninstall,
    FinishMigration
};
enum class State {
    Failed,
    StorageFailed,
    NoSpace,
    RecoveryRequired,
    Current,
    Available,
    Restart,
    Trial,
    Recovered,
    Done
};

struct Result
{
    State state = State::Failed;
    QString detail;
    QString releaseId;
    bool retryDownload = false;
    QString returnTicket{}; // Only a successful Accept may return the trial's ticket.
};

// Called off the GUI thread with exclusive access to the reader profile.
Result transact(const QString &root, Operation operation, const QString &confirmation = {},
                const std::function<bool()> &storageAvailable = {}, const Progress &progress = {},
                UpdateChannel channel = UpdateChannel::Beta);
} // namespace kobalt::update
