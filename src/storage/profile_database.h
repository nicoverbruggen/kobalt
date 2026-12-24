#pragma once
#include <QString>
#include <functional>

class QSqlDatabase;
class QVariant;

namespace kobalt::storage {
// The profile database stays open on the writer thread while Kobalt runs. See
// the profile connection in profile_database.cpp.

// Runs `operation` in a write transaction on the profile database in
// `directory`. Shared profile tables use the same ownership, version and
// durability checks. A false result rolls the transaction back. The handle
// must not escape.
bool profileTransaction(const QString &directory,
                        const std::function<bool(QSqlDatabase &)> &operation,
                        QString *error = nullptr);

// Text from a profile column selected as a BLOB, so that embedded NUL
// characters survive. A field has no byte-order mark: every leading U+FEFF is
// text, and a Qt decoder must not consume it as an encoding signature.
QString profileText(const QVariant &value);
// The UTF-8 bytes to bind for a text column. An empty string binds as empty
// text, not NULL.
QByteArray profileBytes(const QString &text);
// `text` cut to at most `limit` UTF-16 units, without splitting a surrogate pair.
QString boundedText(QString text, int limit);

// Waits for waiting writes, then folds the log into the main file, returns it
// to a rollback journal and closes it. With `keepClosed`, every operation
// fails until reopenProfile(), for example while USB storage is exported or
// the device powers off. An unused profile can be blocked before its first
// database operation without starting the writer thread.
void closeProfile(bool keepClosed = false);
// Use only while retaining profile ownership across a book switch.
void closeProfileAfterBook();
// Drain writes and checkpoint before an immediate switch under the same
// profile ownership. A false result means the connection is closed.
bool prepareProfileSwitch();
// Queues the same close and block on the writer, after the writes already
// waiting there, without waiting for it. `closed` runs on the writer thread.
// The caller decides how long to wait, for example at power-off.
void closeProfileLater(std::function<void()> closed);
// Reject new transactions immediately. In-flight transactions may finish on the writer.
void blockProfile();
void reopenProfile();
// Whether the profile database in `directory` opens. Incompatible is a Kobalt
// database of a version this build does not know. Corrupt is a damaged, empty
// or foreign file. Unavailable means the storage failed. InUse means another
// process holds the file or storage is exported; the file may be fine. A
// database that opens stays open on the writer thread.
enum class ProfileDatabaseState { Missing, Ready, Incompatible, Corrupt, InUse, Unavailable };
ProfileDatabaseState inspectProfileDatabase(const QString &directory, QString *error = nullptr);
// True after an operation met damage in the open database. Prepare the profile
// again before the next book opens.
bool profileNeedsCheck();
// Copies every table of a damaged database into a new one. Damage in an index
// loses nothing, because each index is built again. The repair succeeds only
// if nothing is missing: see the checks in profile_repair.cpp. `moveAside`
// moves the damaged file and its logs to a backup; the damaged file stays in
// place until the copy is complete and synced. Returns false and changes
// nothing if data is missing or the storage fails.
bool repairProfileDatabase(const QString &directory, const std::function<bool()> &moveAside,
                           QString *error = nullptr);
// Finishes a repair that a power loss interrupted after the copy was
// complete. True if there was nothing to finish.
bool finishProfileRepair(const QString &directory, const std::function<bool()> &moveAside);
// Syncs recent commits and folds them into the main file, for example before
// sleep.
void checkpointProfile();
// True when routine commits need durability. A failed checkpoint suppresses
// further attempts for five minutes. Low-battery standby and late sleep saves use it.
bool profileCheckpointDue();
// True while routine commits wait for a sync.
bool profileHasUnsyncedWrites();
// Starts a checkpoint on the writer thread without waiting for it.
void requestProfileCheckpoint();
bool profileCheckpointPending();

// Use WAL NORMAL for transactions started in this scope. There is no extra
// per-commit sync; automatic checkpoints and the rollback-journal fallback
// can still sync. A lifecycle checkpoint makes prior commits durable.
class RoutineWrites
{
public:
    RoutineWrites();
    ~RoutineWrites();
    RoutineWrites(const RoutineWrites &) = delete;
    RoutineWrites &operator=(const RoutineWrites &) = delete;

private:
    bool previous;
};
} // namespace kobalt::storage
