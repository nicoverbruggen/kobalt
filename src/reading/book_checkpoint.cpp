#include "reading_book.h"
#include "appearance_settings.h"
#include "bookmark_session.h"
#include "highlight_session.h"
#include "reader_session.h"
#include "settings/text_presets.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <utility>

namespace kobalt {
namespace {
// The layout memory is a convenience for the next book. Profile preparation
// moves unusable settings aside. If the file is damaged or replaced by a newer
// version while a book is open, a close or checkpoint skips the layout memory
// and still saves the reading position. A read error still fails the save.
bool skipsLayoutMemory(storage::ReadStatus status)
{
    if (status != storage::ReadStatus::Invalid && status != storage::ReadStatus::Unsupported
        && status != storage::ReadStatus::TooLarge)
        return false;
    diagnostic("appearance-settings-skipped", { { "status", storage::readStatusName(status) } },
               DiagnosticSeverity::Warning);
    return true;
}

} // namespace

bool ReadingBook::Persistence::LayoutWriter::save(const QString &path, const QJsonObject &memory,
                                                  Save kind)
{
    const auto settings = storage::readPreferences(path);
    if (settings.status != storage::ReadStatus::Ok
        && settings.status != storage::ReadStatus::Missing)
        return kind == Save::Checkpoint && skipsLayoutMemory(settings.status);
    const auto next = appearance::mergeLayoutMemory(settings.object, memory, margins);
    if (next != settings.object && !storage::writePreferences(path, next))
        return false;
    // Keep this book's values, not the other writer's margins from the file.
    // Failed attempts must retry against the same baseline.
    margins = memory.value(appearance::pageMarginsKey).toObject();
    return true;
}

QJsonObject ReadingBook::checkpointState() const
{
    auto state = session_->state();
    state.remove("main_text_bounded");
    state.remove("main_text_first");
    state.remove("main_text_last");
    state["book"] = identity_;
    state["fingerprint"] = QString::fromLatin1(digest);
    for (auto it = layoutPreferences_.begin(); it != layoutPreferences_.end(); ++it)
        state[it.key()] = it.value();
    if (!dictionaryChoice_.isEmpty())
        state["dictionary_id"] = dictionaryChoice_;
    if (!textPreset_.isEmpty())
        state[textpresets::bookKey] = textPreset_;
    state["schema"] = 1;
    // A fallback does not acknowledge the native location. Retry the import
    // on the next opening, even if a local checkpoint saved the fallback page.
    state["nickel_progress"] = (unresolvedNativeImport ? ReadingProgress{} : baseline).json();
    state["native_import_checked"] = bridge && baseline.valid && !unresolvedNativeImport;
    state["finished_position"] = acceptedFinishedAnchor;
    state["suppress_finish_prompt"] = finishPromptSuppressed;
    state["hide_book_on_sleep_screen"] = hideBookOnSleepScreen_;
    if (memoryLimitWarningDismissed_)
        state["memory_limit_warning_dismissed"] = true;
    else
        state.remove("memory_limit_warning_dismissed");
    if (sleepPositions_.isEmpty())
        state.remove("sleep_positions");
    else
        state["sleep_positions"] = sleepPositions_;
    if (!imageViews.isEmpty())
        state["image_views"] = imageViews;
    // For the Android and desktop library, which shows progress without
    // opening the book.
    if (session_->pages() > 0) {
        state["percent"] = session_->mainPercent();
        state["stats_main_percent"] = session_->statsPercent(false);
        state["stats_volume_percent"] = session_->statsPercent(true);
    }
    state["native_writeback"] = QString::fromLatin1(nativeWriteback.diagnosticName());
    state["sync_pending"] = reconciliation.pending();
    state["native_writeback_error"] = nativeWriteback.message();
    if (!nativeFailure.isEmpty())
        state["native_writeback_failure"] = nativeFailure;
    return state;
}

QJsonObject ReadingBook::persistedCheckpoint(const QJsonObject &state) const
{
    auto checkpoint = preservedState;
    for (auto it = state.begin(); it != state.end(); ++it)
        checkpoint[it.key()] = it.value();
    if (dictionaryChoice_.isEmpty())
        checkpoint.remove("dictionary_id");
    if (textPreset_.isEmpty())
        checkpoint.remove(textpresets::bookKey);
    if (imageViews.isEmpty())
        checkpoint.remove("image_views");
    if (sleepPositions_.isEmpty())
        checkpoint.remove("sleep_positions");
    if (!memoryLimitWarningDismissed_)
        checkpoint.remove("memory_limit_warning_dismissed");
    if (session_->temporaryTypography())
        session_->persistentAppearance().restoreIn(checkpoint);
    // These describe the displayed frame, not a saved reading position. Drop
    // them from imported records too, before comparing checkpoints or applying
    // the record's byte limit. Diagnostic snapshots above keep the full frame.
    for (const auto *key : { "chapter_title",
                             "chapter_page",
                             "chapter_pages",
                             "page",
                             "pages",
                             "next_page",
                             "text_font_face",
                             "embedded_font_count",
                             "cached_pages",
                             "continues_before",
                             "continues_after",
                             "book_fraction",
                             "whole_book_ready",
                             "whole_book_failed",
                             "whole_book_memory_limited",
                             "slice_start",
                             "rough_page",
                             "rough_pages",
                             "rough_item_page",
                             "rough_item_pages",
                             "rough_pages_estimated",
                             "rough_item_pages_estimated",
                             "chapter_load_ms" })
        checkpoint.remove(key);
    const auto fits = [&checkpoint] {
        return QJsonDocument(checkpoint).toJson(QJsonDocument::Compact).size()
                <= storage::maxJsonBytes;
    };
    // Never carry publisher boundaries over from a replaced file. Drop this
    // optional record first if it would displace any reading data.
    if (!state.contains("main_text_hints") || (checkpoint.contains("main_text_hints") && !fits()))
        checkpoint.remove("main_text_hints");
    // The page estimate is optional and can be rebuilt. Its read spine items
    // go first, then the whole record.
    if (checkpoint.contains("page_estimate") && !fits()) {
        auto estimate = checkpoint.value("page_estimate").toObject();
        estimate.remove("read");
        checkpoint["page_estimate"] = estimate;
        if (!fits())
            checkpoint.remove("page_estimate");
    }
    // Image views are optional. Trim their oldest entries rather than letting
    // them prevent a reading-position checkpoint from fitting its record limit.
    auto views = checkpoint.value("image_views").toArray();
    while (!views.isEmpty() && !fits()) {
        views.removeAt(0);
        if (views.isEmpty())
            checkpoint.remove("image_views");
        else
            checkpoint["image_views"] = views;
    }
    return checkpoint;
}

quint64 ReadingBook::Persistence::beginCheckpoint()
{
    // An older write can still land even if its GUI completion is superseded.
    // Only the newest successful completion can establish the stored state again.
    savedCheckpoint = {};
    pendingCheckpoint = {};
    return ++checkpointRequest;
}

void ReadingBook::Persistence::resumeDeferredCheckpoints()
{
    if (!deferredCheckpointEpoch && deferredCloses.isEmpty())
        return;
    const std::weak_ptr<ReadingBook *> guard = source.alive;
    const auto generation = activityGeneration;
    qt::invoke(
            QCoreApplication::instance(),
            [guard, generation] {
                const auto owner = guard.lock();
                if (!owner)
                    return;
                auto &writes = (*owner)->persistence;
                if (writes.activityGeneration != generation || writes.activityPending
                    || writes.appearancePending || writes.closeCheckpointPending)
                    return;
                const auto epoch = std::exchange(writes.deferredCheckpointEpoch, 0);
                saves::settled();
                auto closes = std::exchange(writes.deferredCloses, {});
                if (!closes.isEmpty()) {
                    // Closing captures the latest state and supersedes a waiting
                    // background checkpoint. Keep every close completion.
                    writes.checkpointForClose(
                            [guard, closes](bool saved) {
                                // The close completion holds a locked lifetime guard. Let it
                                // unwind before a callback can destroy the book, so the next
                                // callback sees an expired guard.
                                qt::invoke(
                                        QCoreApplication::instance(),
                                        [guard, closes, saved] {
                                            for (const auto &done : closes) {
                                                if (guard.expired())
                                                    break;
                                                done(saved);
                                            }
                                        },
                                        Qt::QueuedConnection);
                            },
                            epoch);
                } else if (epoch) {
                    QJsonObject ignored;
                    writes.checkpoint(&ignored, true, epoch);
                }
            },
            Qt::QueuedConnection);
}

void flushSleepCheckpoint(BookmarkSession &bookmarks, HighlightSession &highlights)
{
    bookmarks.flush();
    highlights.flush();
    storage::checkpointProfile();
}

QJsonObject ReadingBook::queueCheckpoint()
{
    QJsonObject snapshot;
    persistence.checkpoint(&snapshot, true, positionSaveEpoch);
    return snapshot;
}

bool ReadingBook::checkpoint(QJsonObject *snapshot)
{
    return persistence.checkpoint(snapshot, false, positionSaveEpoch);
}

bool ReadingBook::Persistence::checkpoint(QJsonObject *snapshot, bool background, quint64 epoch)
{
    if (!background) {
        ++activityGeneration;
        if (activityWriter)
            activityWriter->cancel();
        activityPending = false;
        ++appearanceGeneration;
        if (appearanceWriter)
            appearanceWriter->cancel();
        appearancePending = false;
        // This synchronous save replaces the waiting background checkpoint.
        // A queued continuation runs any waiting close after this call returns.
        if (deferredCloses.isEmpty())
            deferredCheckpointEpoch = 0;
        resumeDeferredCheckpoints();
    }
    const auto state = source.checkpointState();
    *snapshot = state;
    // A second writer must not replace its queued checkpoint with a newer
    // position ahead of an older activity snapshot. Wait asynchronously for
    // that snapshot, then capture the current explicit choice.
    if (background && (activityPending || closeCheckpointPending)) {
        deferredCheckpointEpoch = epoch;
        return true;
    }
    const auto checkpoint = source.persistedCheckpoint(state);
    if (background && (checkpoint == pendingCheckpoint || checkpoint == savedCheckpoint))
        return true;
    const auto request = beginCheckpoint();
    const auto persisted = withoutAppearance(checkpoint);
    // A background checkpoint runs while a tap can turn the page, so all of
    // its storage work runs on the writer thread: the first write of an
    // opening can import legacy files. Appearance changes save separately.
    if (background) {
        pendingCheckpoint = checkpoint;
        if (!writer)
            writer = std::make_unique<storage::RecordWriter>();
        const std::weak_ptr<ReadingBook *> guard = source.alive;
        writer->post(
                [paths = source.paths_, identity = source.identity_, persisted,
                 path = source.statePath] {
                    // The next synced commit or lifecycle checkpoint makes this
                    // explicit progress choice durable.
                    storage::RoutineWrites routine;
                    return storage::writeBookCheckpoint(paths, identity, persisted, path);
                },
                [guard, request, epoch](bool saved) {
                    kobalt::qt::invoke(
                            QCoreApplication::instance(),
                            [guard, request, epoch, saved] {
                                if (const auto book = guard.lock())
                                    (*book)->persistence.finishBackgroundCheckpoint(request, epoch,
                                                                                    saved);
                            },
                            Qt::QueuedConnection);
                });
        return true;
    }
    // The profile database has one writer thread. A synchronous checkpoint
    // replaces a queued one there and waits for its result.
    if (!writer)
        writer = std::make_unique<storage::RecordWriter>();
    // writeNow replaces pending work on this writer. A close owns a completion
    // that must still be delivered, even if sleep needs a newer durable save.
    if (closeCheckpointPending)
        writer->flush();
    bool layoutSaved = true;
    if (source.history && source.activeReading.isValid())
        source.history->update(source.readingMilliseconds(), state.value("position").toString());
    const auto historySnapshot =
            source.history ? source.history->snapshot() : ReadingHistory::Snapshot();
    const auto speedState =
            source.speed && source.speed->dirty() ? source.speed->state() : QJsonObject();
    const bool saved = writer->writeNow(
            [paths = source.paths_, identity = source.identity_, persisted, path = source.statePath,
             memory = appearance::layoutMemory(state), layout = layoutWriter,
             rememberAppearance = !source.session_->temporaryTypography(), historySnapshot,
             speedState, &layoutSaved] {
                const bool ok = storage::writeReadingActivity(
                        paths, identity, persisted, speedState, historySnapshot.write, path);
                if (historySnapshot.complete)
                    historySnapshot.complete(ok);
                if (!ok)
                    return false;
                if (!rememberAppearance)
                    return true;
                layoutSaved =
                        layout->save(paths.preferences(), memory, LayoutWriter::Save::Checkpoint);
                return true;
            });
    if (!saved) {
        diagnostic("local-save-failed", {}, DiagnosticSeverity::Error);
        return false;
    }
    if (!layoutSaved) {
        diagnostic("appearance-settings-unsaved", {}, DiagnosticSeverity::Error);
        return false;
    }
    if (storage::profileHasUnsyncedWrites())
        storage::checkpointProfile();
    if (storage::profileHasUnsyncedWrites())
        return false;
    appearanceCheckpointSaved(state);
    recordSavedCheckpoint(checkpoint, epoch);
    activitySaved.restart();
    activityFailed.invalidate();
    if (source.speed && source.speed->state() == speedState)
        source.speed->saved();
    return true;
}

struct ReadingBook::Persistence::CloseCheckpoint
{
    QJsonObject state, speed, rememberedAppearance;
    quint64 request, epoch;
};

std::function<void(const ReadingProgress &)>
ReadingBook::hostProgressAcknowledgement(bool final) const
{
    if (unresolvedNativeImport || bridge)
        return {};
    std::weak_ptr<ReadingBook *> guard;
    if (!final)
        guard = alive;
    return [paths = paths_, identity = identity_, path = statePath, guard,
            fingerprint = QString::fromLatin1(digest)](const ReadingProgress &committed) {
        // The firmware assigns the timestamp. Patch only the matching book,
        // keeping a newer local page if another checkpoint ran in the meantime.
        auto saved = storage::readBookState(paths, identity, path);
        if (saved.status != storage::ReadStatus::Ok || saved.object.value("book") != identity
            || saved.object.value("fingerprint") != fingerprint)
            return;
        if (saved.object.value("nickel_progress").toObject() != committed.json()) {
            saved.object["nickel_progress"] = committed.json();
            if (!storage::writeBookCheckpoint(paths, identity, saved.object, path))
                diagnostic("host-baseline-save-failed", {}, DiagnosticSeverity::Warning);
        }
        qt::invoke(
                QCoreApplication::instance(),
                [guard, committed] {
                    if (auto live = guard.lock()) {
                        auto &book = **live;
                        if (book.baseline == committed)
                            return;
                        book.baseline = committed;
                        book.reconciliation.reset(committed);
                        // A local save queued before this acknowledgement may still
                        // carry the old baseline. Supersede it while the book is live.
                        book.queueCheckpoint();
                    }
                },
                Qt::QueuedConnection);
    };
}

void ReadingBook::checkpointForClose(std::function<void(bool)> done)
{
    persistence.checkpointForClose(std::move(done), positionSaveEpoch);
}

void ReadingBook::Persistence::checkpointForClose(std::function<void(bool)> done, quint64 epoch)
{
    if (activityPending || appearancePending || closeCheckpointPending
        || !deferredCloses.isEmpty()) {
        deferredCheckpointEpoch = epoch;
        deferredCloses.append(std::move(done));
        return;
    }
    if (source.sleepingReading) {
        source.sleepingReading = false;
        source.stopReading(true);
    }
    closeCheckpointPending = true;
    const auto state = source.checkpointState();
    const auto checkpoint = source.persistedCheckpoint(state);
    const auto persisted = withoutAppearance(checkpoint);
    const bool rememberAppearance = !source.session_->temporaryTypography();
    const bool writeSpeed = source.speed && source.speed->dirty();
    const auto speedState = writeSpeed ? source.speed->state() : QJsonObject();
    if (source.history && source.activeReading.isValid())
        source.history->update(source.readingMilliseconds(), state.value("position").toString());
    const auto historySnapshot =
            source.history ? source.history->snapshot() : ReadingHistory::Snapshot();
    const CloseCheckpoint save{ checkpoint, speedState, rememberedAppearance, beginCheckpoint(),
                                epoch };
    if (!writer)
        writer = std::make_unique<storage::RecordWriter>();
    const std::weak_ptr<ReadingBook *> guard = source.alive;
    writer->post(
            [paths = source.paths_, identity = source.identity_, persisted, path = source.statePath,
             memory = appearance::layoutMemory(state), layout = layoutWriter, rememberAppearance,
             historySnapshot, speedState] {
                bool ok = storage::writeReadingActivity(paths, identity, persisted, speedState,
                                                        historySnapshot.write, path);
                if (historySnapshot.complete)
                    historySnapshot.complete(ok);
                // Close still tries the layout write when the book write fails.
                if (rememberAppearance)
                    ok = layout->save(paths.preferences(), memory, LayoutWriter::Save::Checkpoint)
                            && ok;
                // An unchanged book record can leave an earlier routine save in
                // WAL. Complete its sync before declaring the close saved.
                if (storage::profileHasUnsyncedWrites())
                    storage::checkpointProfile();
                return ok && !storage::profileHasUnsyncedWrites();
            },
            [guard, save, done = std::move(done)](bool saved) {
                kobalt::qt::invoke(
                        QCoreApplication::instance(),
                        [guard, save, saved, done] {
                            if (const auto book = guard.lock())
                                (*book)->persistence.finishCloseCheckpoint(save, saved, done);
                        },
                        Qt::QueuedConnection);
            });
}

void ReadingBook::Persistence::finishCloseCheckpoint(const CloseCheckpoint &save, bool saved,
                                                     std::function<void(bool)> done)
{
    if (source.history && source.history->saving()) {
        // The history writer reports when its write ends.
        const std::weak_ptr<ReadingBook *> guard = source.alive;
        saveWait.after([guard, save, saved, done] {
            if (const auto book = guard.lock())
                (*book)->persistence.finishCloseCheckpoint(save, saved, done);
        });
        return;
    }
    // `saved` covers the reading history of this checkpoint, which commits in the
    // same transaction. History recorded since then belongs to the next save.
    closeCheckpointPending = false;
    saves::settled();
    if (saved && save.request == checkpointRequest) {
        recordSavedCheckpoint(save.state, save.epoch);
        if (rememberedAppearance == save.rememberedAppearance)
            appearanceCheckpointSaved(save.state);
        activitySaved.restart();
        activityFailed.invalidate();
        if (source.speed && source.speed->state() == save.speed)
            source.speed->saved();
    } else if (!saved) {
        diagnostic("local-close-save-failed", {}, DiagnosticSeverity::Error);
    }
    resumeDeferredCheckpoints();
    done(saved);
}

void ReadingBook::Persistence::recordSavedCheckpoint(const QJsonObject &checkpoint, quint64 epoch)
{
    savedCheckpoint = checkpoint;
    if (source.positionSaved)
        source.positionSaved(checkpoint.value("position").toString(), epoch);
}

void ReadingBook::Persistence::finishBackgroundCheckpoint(quint64 request, quint64 epoch,
                                                          bool saved)
{
    if (request != checkpointRequest)
        return;
    const auto checkpoint = std::exchange(pendingCheckpoint, QJsonObject());
    saves::settled();
    if (saved) {
        recordSavedCheckpoint(checkpoint, epoch);
        return;
    }
    // A background save is transient: the next save, sleep or close writes
    // the same state again, and close reports its own failure. Log it only.
    diagnostic("local-save-failed", { { "background", true } }, DiagnosticSeverity::Error);
    if (source.checkpointFailed)
        source.checkpointFailed();
}
} // namespace kobalt
