#include "reading_book.h"
#include "appearance_settings.h"
#include "reader_session.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QTimer>
#include <utility>

namespace kobalt {
// The book record without the layout and margins, which live in the reader
// preferences instead.
QJsonObject ReadingBook::Persistence::withoutAppearance(QJsonObject record)
{
    for (const auto *key : appearance::layoutKeys)
        record.remove(key);
    for (const auto *key : appearance::marginKeys)
        record.remove(key);
    return record;
}

void ReadingBook::Persistence::initialize()
{
    layoutWriter = std::make_shared<LayoutWriter>();
    layoutWriter->margins = appearance::layoutMemory(source.session_->state())
                                    .value(appearance::pageMarginsKey)
                                    .toObject();
    activitySaved.start();
    activityFailed.invalidate();
    appearanceFailed.invalidate();
}

void ReadingBook::Persistence::closeWriters()
{
    ++activityGeneration;
    ++appearanceGeneration;
    activityWriter.reset();
    appearanceWriter.reset();
    writer.reset();
    speedWriter.reset();
    dictionaryWriter.reset();
}

bool ReadingBook::discardQueuedWrites()
{
    return persistence.discardQueuedWrites();
}

bool ReadingBook::savesPending() const
{
    return persistence.savesPending();
}

bool ReadingBook::Persistence::discardQueuedWrites()
{
    source.discardSaves = true;
    // Discarded jobs have no completion. Retire their pending state and
    // invalidate late replies and retries. The writers still track active I/O.
    beginCheckpoint();
    ++activityGeneration;
    ++appearanceGeneration;
    activityPending = appearancePending = closeCheckpointPending = false;
    deferredCheckpointEpoch = 0;
    deferredCloses.clear();
    bool idle = !source.history || source.history->discardQueuedWrites();
    for (const auto *slot :
         { &writer, &activityWriter, &appearanceWriter, &speedWriter, &dictionaryWriter }) {
        if (*slot && !(*slot)->discardQueued())
            idle = false;
    }
    return idle;
}

bool ReadingBook::Persistence::savesPending() const
{
    return activityPending || appearancePending || deferredCheckpointEpoch
            || !deferredCloses.isEmpty() || (activityWriter && !activityWriter->idle())
            || (appearanceWriter && !appearanceWriter->idle()) || closeCheckpointPending
            || !pendingCheckpoint.isEmpty() || (writer && !writer->idle())
            || (source.history && source.history->saving())
            || (speedWriter && !speedWriter->idle());
}

bool ReadingBook::checkpointReadingHistory(bool background)
{
    if (!history)
        return true;
    if (activeReading.isValid())
        history->update(readingMilliseconds(), session_->state().value("position").toString());
    return history->save(background);
}

struct ReadingBook::Persistence::ActivitySave
{
    QJsonObject checkpoint, persisted, speed;
    ReadingHistory::Snapshot history;
    bool durable = false;
    quint64 generation = 0, epoch = 0;
};

bool ReadingBook::activitySaveCoolingDown() const
{
    return persistence.activitySaveCoolingDown();
}

bool ReadingBook::activitySaveDue(int intervalMilliseconds) const
{
    return persistence.activitySaveDue(intervalMilliseconds);
}

void ReadingBook::saveReadingActivity(bool durable)
{
    persistence.saveReadingActivity(durable);
}

bool ReadingBook::Persistence::activitySaveCoolingDown() const
{
    return activityFailed.isValid() && activityFailed.elapsed() < 300000;
}

bool ReadingBook::Persistence::activitySaveDue(int intervalMilliseconds) const
{
    return !activityPending && !activitySaveCoolingDown()
            && activitySaved.elapsed() >= intervalMilliseconds;
}

void ReadingBook::Persistence::saveReadingActivity(bool durable)
{
    if (activityPending || deferredCheckpointEpoch || !deferredCloses.isEmpty()
        || closeCheckpointPending || activitySaveCoolingDown())
        return;
    retryAppearanceSave();
    auto save = std::make_shared<ActivitySave>();
    save->checkpoint = source.persistedCheckpoint(source.checkpointState());
    save->persisted = withoutAppearance(save->checkpoint);
    if (source.speed && source.speed->dirty())
        save->speed = source.speed->state();
    if (source.history) {
        if (source.activeReading.isValid())
            source.history->update(source.readingMilliseconds(),
                                   source.session_->state().value("position").toString());
        save->history = source.history->snapshot();
    }
    save->durable = durable;
    beginCheckpoint();
    save->generation = ++activityGeneration;
    save->epoch = source.positionSaveEpoch;
    activityPending = true;
    if (!activityWriter)
        activityWriter = std::make_unique<storage::RecordWriter>();
    writeActivity(std::move(save), 0);
}

void ReadingBook::Persistence::writeActivity(std::shared_ptr<ActivitySave> save, int attempt)
{
    const std::weak_ptr<ReadingBook *> guard = source.alive;
    activityWriter->post(
            [paths = source.paths_, identity = source.identity_, path = source.statePath, save] {
                bool ok;
                {
                    storage::RoutineWrites routine;
                    ok = storage::writeReadingActivity(paths, identity, save->persisted,
                                                       save->speed, save->history.write, path);
                }
                if (ok && save->durable) {
                    storage::checkpointProfile();
                    ok = !storage::profileHasUnsyncedWrites();
                }
                if (save->history.complete)
                    save->history.complete(ok);
                return ok;
            },
            [guard, save, attempt](bool ok) {
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, save, attempt, ok] {
                            if (const auto owner = guard.lock())
                                (*owner)->persistence.finishActivity(save, attempt, ok);
                        },
                        Qt::QueuedConnection);
            });
}

void ReadingBook::Persistence::finishActivity(const std::shared_ptr<ActivitySave> &save,
                                              int attempt, bool ok)
{
    if (activityGeneration != save->generation)
        return;
    if (!ok && attempt < 2) {
        const std::weak_ptr<ReadingBook *> guard = source.alive;
        QTimer::singleShot(100, QCoreApplication::instance(), [guard, save, attempt] {
            if (const auto owner = guard.lock())
                if ((*owner)->persistence.activityGeneration == save->generation)
                    (*owner)->persistence.writeActivity(save, attempt + 1);
        });
        return;
    }
    activityPending = false;
    saves::settled();
    if (ok) {
        activitySaved.restart();
        activityFailed.invalidate();
        recordSavedCheckpoint(save->checkpoint, save->epoch);
        if (source.speed && source.speed->state() == save->speed)
            source.speed->saved();
    } else {
        activityFailed.start();
        diagnostic("reading-activity-unsaved", { { "attempts", attempt + 1 } },
                   DiagnosticSeverity::Error);
    }
    resumeDeferredCheckpoints();
    if (!ok && source.checkpointFailed)
        source.checkpointFailed();
}

void ReadingBook::rememberAppearance()
{
    persistence.rememberAppearance();
}

void ReadingBook::retryAppearanceSave()
{
    persistence.retryAppearanceSave();
}

void ReadingBook::Persistence::rememberAppearance()
{
    if (source.session_->temporaryTypography())
        return;
    const auto next = appearance::layoutMemory(source.checkpointState());
    if (next == rememberedAppearance && !appearanceDirty)
        return;
    rememberedAppearance = next;
    appearanceDirty = true;
    retryAppearanceSave();
}

void ReadingBook::Persistence::retryAppearanceSave()
{
    if (!appearanceDirty || appearancePending
        || (appearanceFailed.isValid() && appearanceFailed.elapsed() < 300000))
        return;
    appearancePending = true;
    ++appearanceGeneration;
    writeAppearance(0);
}

void ReadingBook::Persistence::writeAppearance(int attempt)
{
    const auto appearance = rememberedAppearance;
    const auto generation = appearanceGeneration;
    if (!appearanceWriter)
        appearanceWriter = std::make_unique<storage::RecordWriter>();
    const std::weak_ptr<ReadingBook *> guard = source.alive;
    appearanceWriter->post(
            [path = source.paths_.preferences(), layout = layoutWriter, appearance] {
                return layout->save(path, appearance, LayoutWriter::Save::Background);
            },
            [guard, appearance, generation, attempt](bool ok) {
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, appearance, generation, attempt, ok] {
                            if (const auto owner = guard.lock())
                                (*owner)->persistence.finishAppearance(appearance, generation,
                                                                       attempt, ok);
                        },
                        Qt::QueuedConnection);
            });
}

void ReadingBook::Persistence::finishAppearance(const QJsonObject &appearance, quint64 generation,
                                                int attempt, bool ok)
{
    if (appearanceGeneration != generation)
        return;
    if (ok && appearance != rememberedAppearance) {
        writeAppearance(0);
        return;
    }
    if (!ok && attempt < 2) {
        const std::weak_ptr<ReadingBook *> guard = source.alive;
        QTimer::singleShot(100, QCoreApplication::instance(), [guard, generation, attempt] {
            if (const auto owner = guard.lock())
                if ((*owner)->persistence.appearanceGeneration == generation)
                    (*owner)->persistence.writeAppearance(attempt + 1);
        });
        return;
    }
    appearancePending = false;
    saves::settled();
    appearanceDirty = !ok;
    if (ok)
        appearanceFailed.invalidate();
    else {
        appearanceFailed.start();
        diagnostic("appearance-settings-unsaved", { { "attempts", attempt + 1 } },
                   DiagnosticSeverity::Error);
    }
    resumeDeferredCheckpoints();
}

void ReadingBook::Persistence::appearanceCheckpointSaved(const QJsonObject &state)
{
    if (source.session_->temporaryTypography())
        return;
    rememberedAppearance = appearance::layoutMemory(state);
    appearanceDirty = false;
    appearanceFailed.invalidate();
}

void ReadingBook::Persistence::saveSpeed()
{
    if (!source.speed || !source.speed->dirty())
        return;
    if (!speedWriter)
        speedWriter = std::make_unique<storage::RecordWriter>();
    const auto state = source.speed->state();
    const bool saved = speedWriter->writeNow(
            [directory = source.paths_.directory, path = source.paths_.readingSpeed(), state] {
                storage::RoutineWrites routine;
                return storage::writeRecord(directory, "reading-speed", path, state);
            });
    if (saved)
        source.speed->saved();
    else
        diagnostic("reading-speed-unsaved", {}, DiagnosticSeverity::Error);
}

void ReadingBook::saveDictionaryChoice(const QString &id, std::function<void(bool)> done)
{
    persistence.saveDictionaryChoice(id, std::move(done));
}

void ReadingBook::Persistence::saveDictionaryChoice(const QString &id,
                                                    std::function<void(bool)> done)
{
    if (source.discardSaves) {
        done(false);
        return;
    }
    if (id == source.dictionaryChoice_) {
        done(true);
        return;
    }
    auto checkpoint = withoutAppearance(source.persistedCheckpoint(source.checkpointState()));
    if (id.isEmpty())
        checkpoint.remove("dictionary_id");
    else
        checkpoint["dictionary_id"] = id;
    if (!dictionaryWriter)
        dictionaryWriter = std::make_unique<storage::RecordWriter>();
    // Known exception: like a settings change, the choice waits for its write,
    // so the dictionary panel never shows a save in progress.
    mainthread::AllowBlocking allow("settings write");
    const bool saved =
            dictionaryWriter->writeNow([paths = source.paths_, identity = source.identity_,
                                        checkpoint, path = source.statePath] {
                return storage::writeBookDictionaryChoice(paths, identity, checkpoint, path);
            });
    if (saved)
        source.dictionaryChoice_ = id;
    done(saved);
}
} // namespace kobalt
