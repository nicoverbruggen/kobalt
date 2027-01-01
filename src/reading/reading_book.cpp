#include "support/strings.h"
#include "support/save_wait.h"
#include "reading_book.h"
#include "settings/text_presets.h"
#include "appearance_settings.h"
#include "settings/session_timeout.h"
#include "reader_session.h"
#include "storage/reader_storage.h"
#include "storage/annotation_database.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QDateTime>
#include <cmath>

namespace kobalt {
namespace {
constexpr int maxImageViews = 64;

bool validImageId(const QString &id)
{
    if (id.size() != 64)
        return false;
    for (const auto c : id)
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
            return false;
    return true;
}

bool validImageView(const QJsonObject &view)
{
    for (const auto *key : { "zoom", "x", "y" }) {
        const auto value = view.value(key);
        if (!value.isDouble() || !std::isfinite(value.toDouble()))
            return false;
    }
    return view["zoom"].toDouble() >= 1 && view["zoom"].toDouble() <= 8 && view["x"].toDouble() >= 0
            && view["x"].toDouble() <= 1 && view["y"].toDouble() >= 0 && view["y"].toDouble() <= 1;
}

} // namespace

ReadingBook::ReadingBook(std::unique_ptr<ReaderSession> session, QString statePath,
                         storage::Paths paths, QString identity, QByteArray digest,
                         std::unique_ptr<ReadingBridge> bridge, ReadingProgress baseline,
                         ReadingProgress diskBaseline, QString sourceKey,
                         ReadingHistory::UtcClock utc, ReadingTimer::Clock readingClock,
                         QByteArray filenameFingerprint)
    : unresolvedNativeImport(session->nativePositionFallback()),
      session_(std::move(session)),
      statePath(std::move(statePath)),
      identity_(std::move(identity)),
      paths_(std::move(paths)),
      digest(std::move(digest)),
      checkpointFingerprint(QString::fromLatin1(
              filenameFingerprint.isEmpty() ? this->digest : filenameFingerprint)),
      bridge(std::move(bridge)),
      nativeSync(this->bridge ? this->bridge->nativeSyncPolicy() : NativeSyncPolicy{}),
      baseline(std::move(baseline)),
      reconciliation(std::move(diskBaseline),
                     this->bridge ? this->bridge->positionNormalization() : nullptr),
      activeReading(std::move(readingClock))
{
    this->utc = utc ? std::move(utc)
                    : ReadingHistory::UtcClock([] { return QDateTime::currentMSecsSinceEpoch(); });
    sourceKey_ = sourceKey;
    auto saved = storage::readBookState(paths_, identity_, this->statePath).object;
    // Privacy belongs to the publication, including after Mark as unread.
    hideBookOnSleepScreen_ = saved.value("book").toString() == identity_
            && saved.value("hide_book_on_sleep_screen").toBool(false);
    memoryLimitWarningDismissed_ = saved.value("book").toString() == identity_
            && saved.value("memory_limit_warning_dismissed").toBool(false);
    if (saved.value("book").toString() == identity_)
        sleepPositions_ = saved.value("sleep_positions").toObject();
    // The native opener resets its snapshot before the database record is
    // replaced. Apply the same reset before retaining fields or preferences.
    if (this->bridge)
        resetNativeUnread(saved, reconciliation.baseline());
    preservedState = saved;
    preservedState.remove("uses_document_key");
    if (!filenameFingerprint.isEmpty() && !session_->sourceHash().isEmpty()) {
        preservedState["document_fingerprint"] = QString::fromLatin1(session_->sourceHash());
        if (this->digest == session_->sourceHash())
            preservedState["uses_document_key"] = true;
    } else {
        preservedState.remove("document_fingerprint");
    }
    nativeFailure = saved.value("native_writeback_failure").toObject();
    if (saved.value("book").toString() == identity_) {
        for (const auto &value : saved.value("image_views").toArray()) {
            const auto view = value.toObject();
            rememberImageView(view.value("id").toString(), view);
        }
    }
    if (saved.value("book").toString() == identity_)
        finishPromptSuppressed = saved.value("suppress_finish_prompt").toBool(false);
    // A reload opens the book that was just open, at the same place. A book
    // marked finished stays finished, and the host library keeps the status
    // that the close left: the first opening already marked the book as read.
    if (session_->openedForReload()) {
        if (saved.value("book").toString() == identity_)
            acceptedFinishedAnchor = saved.value("finished_position").toString();
        openingStatusAttempted = true;
    }
    const auto preferences = appearance::readerPreferences(
            storage::readPreferences(paths_.preferences()).object,
            saved.value("book").toString() == identity_ ? saved : QJsonObject());
    for (const auto *key : appearance::layoutKeys)
        if (preferences.contains(key))
            layoutPreferences_[key] = preferences.value(key);
    if (saved.value("book").toString() == identity_)
        dictionaryChoice_ = saved.value("dictionary_id").toString();
    if (session_->savedStateMatched() && saved.value("book").toString() == identity_) {
        textPreset_ = saved.value(textpresets::bookKey).toString().left(64);
    } else {
        const auto choice = textpresets::newBookChoice(preferences);
        if (choice != "last" && choice != "book")
            textPreset_ = choice;
    }
    // Qt 5.2 leaves a default-constructed QElapsedTimer uninitialized, so
    // isValid() is not reliable until the timer is invalidated or started.
    progressPoll.invalidate();
    activeReading.invalidate();
    persistence.initialize();
    if (annotationDatabaseEnabled())
        history = std::make_unique<ReadingHistory>(paths_.directory, identity_, this->digest,
                                                   std::move(sourceKey), session_->title(),
                                                   session_->author(), this->utc);
    if (!this->bridge) {
        speed = std::make_unique<ReadingSpeed>();
        speed->restore(storage::readRecord(paths_.directory, "reading-speed", paths_.readingSpeed())
                               .object);
    }
    if (session_->recoveredOpeningPosition()) {
        // The saved position is replaced for good, so record what it was.
        diagnostic("position-recovered",
                   { { "previous", preservedState.value("position").toString() },
                     { "position", session_->state().value("position").toString() } },
                   DiagnosticSeverity::Warning);
        queueCheckpoint();
    }
}

ReadingBook::~ReadingBook()
{
    sleepingReading = false;
    if (!discardSaves) {
        if (history)
            stopReading();
        else
            persistence.saveSpeed();
    }
    persistence.closeWriters();
}

bool ReadingBook::deviceTransition() const
{
    return bridge && bridge->deviceTransition();
}

bool ReadingBook::canWriteNative() const
{
    return bridge && bridge->writable();
}

void ReadingBook::releaseNative(bool save)
{
    sleepingReading = false;
    stopReading(true, save);
    ++nativeFinishGeneration;
    const auto callbacks = std::exchange(nativeFinishCallbacks, {});
    bridge.reset();
    released = true;
    // Destroying a native session cancels its callbacks. Release callers that
    // were waiting so their local disposal barrier can retry without it.
    for (const auto &callback : callbacks)
        callback(NativeActivityResult::Abandoned);
}

void ReadingBook::finishReading(std::function<void(NativeActivityResult)> done)
{
    sleepingReading = false;
    stopReading(true);
    drainReadingSave(std::move(done));
}

void ReadingBook::drainReadingSave(std::function<void(NativeActivityResult)> done)
{
    if (!bridge) {
        done(NativeActivityResult::NotRequired);
        return;
    }
    nativeFinishCallbacks.append(std::move(done));
    if (nativeFinishCallbacks.size() > 1)
        return;
    const auto generation = ++nativeFinishGeneration;
    const std::weak_ptr<ReadingBook *> guard = alive;
    bridge->finishReading([guard, generation](NativeActivityResult result) {
        // Whatever the bridge did, its reading save is no longer pending.
        saves::settled();
        if (const auto book = guard.lock())
            (*book)->finishNativeReading(generation, result);
    });
}

void ReadingBook::finishNativeReading(quint64 generation, NativeActivityResult result)
{
    if (generation != nativeFinishGeneration)
        return;
    const auto callbacks = std::exchange(nativeFinishCallbacks, {});
    for (const auto &callback : callbacks)
        callback(result);
}

bool ReadingBook::readingSavePending() const
{
    return bridge && bridge->readingSavePending();
}

void ReadingBook::retryFailedReadingSave(std::function<void(NativeActivityResult)> done,
                                         ReadingSaveRetry mode)
{
    if (bridge)
        bridge->retryFailedReadingSave(std::move(done), mode);
    else if (done)
        done(NativeActivityResult::NotRequired);
}

void ReadingBook::setReadingMenuPaused(bool paused)
{
    if (readingMenuPaused == paused)
        return;
    if (activeReading.isValid()) {
        if (paused) {
            completedReadingMilliseconds += activeReading.elapsed();
            // Credit the page to the hour it was read, even if the menu stays open overnight.
            if (history)
                history->update(completedReadingMilliseconds,
                                session_->state().value("position").toString());
        } else {
            activeReading.start();
        }
    }
    readingMenuPaused = paused;
}

void ReadingBook::observeReading(bool learnPace)
{
    // Reading continues around these stops, so none of them waits for storage.
    const bool transition = deviceTransition();
    if (released || (bridge && !transition && !bridge->writable())) {
        stopReading(true, !transition);
        return;
    }
    if (session_->renderProgress().active) {
        pauseLocalPace();
    }
    if (session_->busy())
        return;
    if (session_->image().isNull() || !session_->error().isEmpty()) {
        stopReading(true, !transition);
        return;
    }
    if (!activeReading.isValid()) {
        if (sleepingReading) {
            const auto now = utc();
            if (sleepingTimeout > 0 && now >= sleepingAt && now - sleepingAt >= sleepingTimeout) {
                if (history)
                    history->stop(completedReadingMilliseconds,
                                  session_->state().value("position").toString());
                sessionBaseline = completedReadingMilliseconds;
                pageTurns = 0;
            }
        }
        sleepingReading = false;
        activeReading.start();
        if (history) {
            history->start(completedReadingMilliseconds,
                           session_->state().value("position").toString());
        }
    }
    if (speed) {
        if (learnPace) {
            speed->observe(readingActivity(), readingMilliseconds());
        } else {
            speed->pause();
        }
    }
    if (bridge && !transition)
        bridge->observeReading(readingActivity());
}

ReadingActivity ReadingBook::readingActivity() const
{
    QString error;
    const auto nativePosition = session_->savedNativePosition(&error);
    return { session_->state().value("position").toString(),
             // Session events use whole-volume progress capped at 99%.
             qMin(99.0, double(session_->progressPercent())), session_->bookPage(),
             session_->bookPages(), session_->turnDirection(), session_->totalWords(),
             session_->chapterGraph(), session_->graphSelection(),
             error.isEmpty() ? nativePosition : QString() };
}

ReadingEstimates ReadingBook::estimates(bool wholeVolume) const
{
    auto activity = readingActivity();
    const bool bounded = !wholeVolume && session_->hasMainTextBoundary();
    if (bounded)
        activity.estimateRange = session_->mainWordRange();
    if (speed)
        return speed->estimates(activity);
    if (bridge && !released && bridge->writable()) {
        ReadingEstimates result;
        if (bridge->estimates(activity, &result))
            return result;
    }

    const auto reading = readingMilliseconds();
    const auto pageTime = pace_.estimate(1, reading);
    const int chapterLeft = session_->chapterPages() > 0
            ? session_->chapterPages() - session_->chapterPage() + 1
            : -1;
    const int bookLeft =
            activity.pages > 0 && activity.page >= 0 ? qMax(0, activity.pages - activity.page) : -1;
    ReadingEstimates result{ pace_.estimate(chapterLeft, reading),
                             pace_.estimate(bookLeft, reading), pageTime < 0 };
    if (bounded) {
        const auto chapter = wordEstimates::readingChapter(activity);
        const double wordsPerPage = chapter.words > 0 ? double(chapter.words) / chapter.pages
                : activity.pages > 0                  ? double(activity.totalWords) / activity.pages
                                                      : 0;
        const double perWord = wordsPerPage > 0 && pace_.forwardTurns() > 0
                ? double(reading) / pace_.forwardTurns() / wordsPerPage
                : 0;
        result.bookMilliseconds = wordEstimates::boundedBookTime(
                activity, chapter, result.chapterMilliseconds, perWord);
    }
    return result;
}

void ReadingBook::sleepReading(const QJsonObject &preferences)
{
    if (!sleepingReading) {
        sleepingReading = true;
        sleepingAt = utc();
        sleepingTimeout = sessionTimeout::milliseconds(preferences);
    }
    stopReading();
}

void ReadingBook::stopReading(bool background, bool nativeAllowed)
{
    if (activeReading.isValid()) {
        completedReadingMilliseconds = readingMilliseconds();
        activeReading.invalidate();
    }
    // Freeze the duration before history work so both use the same boundary.
    if (history) {
        const auto position = session_->state().value("position").toString();
        if (sleepingReading)
            history->pause(completedReadingMilliseconds, position);
        else
            history->stop(completedReadingMilliseconds, position);
    }
    // Pause the host's interval. Kobo ends it at the boundary, inside the
    // transaction that saves the host's progress, as Nickel's reader does.
    if (bridge && nativeAllowed)
        bridge->stopReading(readingActivity());
    if (!background)
        checkpointReadingHistory();
    if (speed) {
        speed->pause();
        if (!background)
            persistence.saveSpeed();
    }
}

QString ReadingBook::readingDay() const
{
    return history ? history->day()
                   : QDateTime::fromMSecsSinceEpoch(utc()).date().toString(Qt::ISODate);
}

QString ReadingBook::readingOpeningId() const
{
    return history ? history->openingId() : QString();
}

void ReadingBook::loadTodayReading()
{
    const auto day = readingDay();
    if (todayReadingDate == day)
        return;

    // dayTotal uses the profile worker. Queue the read there directly so a
    // book can open even when there is no room for another thread stack.
    // Each request owns its result. A late read cannot overwrite a new day.
    static storage::RecordWriter totals(storage::RecordWriter::Delivery::All);
    todayReadingDate = day;
    todayReading = std::make_shared<std::atomic<qint64>>(0);
    if (!totals.tryPost([result = todayReading, directory = paths_.directory, day,
                         opening = readingOpeningId()] {
            const auto value = ReadingHistory::dayTotal(directory, day, opening);
            if (value >= 0)
                result->store(value);
            return value >= 0;
        })) {
        todayReading.reset();
    }
}

void ReadingBook::reloadTodayReading()
{
    todayReadingDate.clear();
    loadTodayReading();
}

qint64 ReadingBook::readingDayMilliseconds()
{
    loadTodayReading();
    if (history && activeReading.isValid())
        history->update(readingMilliseconds(), session_->state().value("position").toString());
    return (todayReading ? todayReading->load() : 0)
            + (history ? history->dayMilliseconds(readingDay()) : 0);
}

QMap<QDate, qint64> ReadingBook::readingDays()
{
    QMap<QDate, qint64> result;
    if (!history)
        return result;
    if (activeReading.isValid())
        history->update(readingMilliseconds(), session_->state().value("position").toString());
    const auto &days = history->dayTotals();
    for (auto it = days.cbegin(); it != days.cend(); ++it)
        result.insert(QDate::fromString(it.key(), Qt::ISODate), it.value());
    return result;
}

qint64 ReadingBook::readingMilliseconds() const
{
    return completedReadingMilliseconds
            + (activeReading.isValid() && !readingMenuPaused ? activeReading.elapsed() : 0);
}

bool ReadingBook::offerFinish() const
{
    return !finishPromptSuppressed && canFinish();
}

bool ReadingBook::canFinish() const
{
    if (released || (bridge && !bridge->writable()) || session_->busy() || session_->pages() <= 0
        || !session_->error().isEmpty())
        return false;
    const auto anchor = session_->state().value("position").toString();
    if (anchor.isEmpty() || anchor == acceptedFinishedAnchor)
        return false;
    // Nickel asks on exit at 90%. Include the final page of very short books,
    // and the last page of the text before trailing non-linear sections.
    // With only a part of the book laid out, its pages are not those of the
    // book: the percent of the whole book decides.
    if (session_->state().contains("book_fraction"))
        return session_->progressFraction() >= 0.9
                || (!session_->continuesAfter() && session_->nextPage() == session_->page());
    return session_->page() * 10 >= session_->pages() * 9
            || session_->nextPage() == session_->page();
}

void ReadingBook::markFinished()
{
    if (canFinish())
        acceptedFinishedAnchor = session_->state().value("position").toString();
}

bool ReadingBook::finishedHere() const
{
    return !acceptedFinishedAnchor.isEmpty()
            && acceptedFinishedAnchor == session_->state().value("position").toString();
}

ReadingProgress ReadingBook::readProgress() const
{
    return bridge ? bridge->read() : ReadingProgress{};
}

void ReadingBook::observeProgress()
{
    if (bridge)
        reconciliation.observe(bridge->read());
}

void ReadingBook::pollProgress()
{
    if (!bridge)
        return;
    // Nickel's saved position changes after sync, account updates and USB, and
    // its signals report each one. Read only then. A bridge without those
    // signals is also read once a minute. The minute tick can come a little
    // early, so accept it after 55 seconds.
    bool changed = bridge->takeChange();
    if (changed)
        progressRetries = 3;
    else
        changed = std::exchange(progressRetry, false);
    const bool due = !bridge->signalsChanges()
            && (!progressPoll.isValid() || progressPoll.elapsed() >= 55000);
    ReadingProgress progress;
    if (!bridge->poll(changed || due, progress))
        return;
    reconciliation.observe(progress);
    // Nickel can still hold its database right after a sync. A failed read
    // tries again on the next checks, up to three times, so the synced
    // position is not lost and a position that never decodes stops costing reads.
    progressRetry = !progress.valid && bridge->signalsChanges() && progressRetries > 0;
    if (progressRetry)
        --progressRetries;
    progressPoll.restart();
    if (!reconciliation.pending() && reconciliation.baseline().valid)
        baseline = reconciliation.baseline();
}

void ReadingBook::acceptHostProgress(const ReadingProgress &row)
{
    reconciliation.reset(row);
    acknowledge(row, true);
}

void ReadingBook::acknowledge(const ReadingProgress &shown, bool moved, bool importFailed)
{
    unresolvedNativeImport = importFailed;
    reconciliation.acknowledge(shown);
    baseline = reconciliation.baseline();
    acceptedFinishedAnchor =
            moved && shown.status == 2 ? session_->state().value("position").toString() : QString();
}

void ReadingBook::requestBookmark()
{
    if (bridge && usesNativeCloudSync() && !deviceTransition() && !reconciliation.pending())
        bridge->requestBookmark(
                [this](const ReadingProgress &reply) { reconciliation.offerBookmark(reply); });
}

void ReadingBook::markNativeReading()
{
    if (std::exchange(openingStatusAttempted, true))
        return;
    if (!bridge || unresolvedNativeImport || !canWriteNative() || reconciliation.pending())
        return;
    mainthread::AllowBlocking allow("opening status before reader input");
    const auto result = bridge->markReading();
    if (!activityCompleted(result)) {
        diagnostic("native-opening-status-failed", {}, DiagnosticSeverity::Warning);
        return;
    }
    if (result == NativeActivityResult::NotRequired)
        return;
    baseline.status = 1;
    auto acknowledged = reconciliation.baseline();
    acknowledged.status = 1;
    reconciliation.reset(acknowledged);
}

NativeSaveResult ReadingBook::writeNative(const QString &location, const QString &mappingError,
                                          bool wholeVolume)
{
    if (!bridge || unresolvedNativeImport) {
        nativeWriteback = NativeSaveResult::localOnly();
        return nativeSaveResult();
    }
    // The host decides whether this publication supports an activity-only
    // update when its exact position cannot be mapped.
    const bool timeOnly = !mappingError.isEmpty();
    QString error = timeOnly && !bridge->allowsUnmappedPosition() ? mappingError : QString();
    // Unsupported mappings intentionally stay local. Storage failures do not.
    nativeWriteback =
            error.isEmpty() ? NativeSaveResult::rejected() : NativeSaveResult::localOnly(error);
    if (error.isEmpty() && canWriteNative()) {
        const auto current = bridge->read(&error);
        reconciliation.observe(current);
        if (reconciliation.pending())
            return nativeSaveResult();
        if (reconciliation.mayWrite(current)) {
            // The same whole percentage as Kobalt's own views. The firmware 4
            // bridge keeps an unfinished book below 100, as Nickel's reader does.
            const double percent = session_->statsPercent(wholeVolume);
            const bool preserveFinished = finishedHere();
            diagnostic("native-save-start");
            const auto activity = readingActivity();
            const auto epoch = positionSaveEpoch;
            nativeWriteback = bridge->write(current, timeOnly ? QString() : location, percent,
                                            preserveFinished, activity);
            error = nativeWriteback.message();
            if (nativeWriteback.saved()) {
                baseline = nativeWriteback.baseline();
                reconciliation.reset(baseline);
                if (!timeOnly && nativeWriteback.status() == NativeSaveResult::Status::Saved
                    && positionSaved)
                    positionSaved(activity.position, epoch);
            } else {
                // A commit can lose a race after the earlier read. Ask about
                // that update before letting the window finish its exit.
                observeProgress();
                if (reconciliation.pending() && canWriteNative())
                    return nativeSaveResult();
            }
        } else {
            if (error.isEmpty())
                error = strings::get("error.nickel_progress_changed_before_exit");
            nativeWriteback = NativeSaveResult::progressChanged(error);
        }
    } else if (error.isEmpty()) {
        error = strings::get(
                "error.nickel_save_deferred_while_progress_or_device_state_is_unresolved");
        nativeWriteback = NativeSaveResult::deferred(error);
    }
    const bool failed = nativeWriteback.failed() || !error.isEmpty();
    auto fields = qt::object({ { "result", nativeWriteback.diagnosticName() },
                               { "mapping_failed", timeOnly },
                               { "failed", failed },
                               { "error_code",
                                 failed && error.isEmpty() ? QStringLiteral("unknown")
                                                           : diagnosticErrorCode(error) },
                               { "mapping_error_code", diagnosticErrorCode(mappingError) } });
    if (failed || timeOnly) {
        nativeFailure = fields;
        nativeFailure["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    }
    diagnostic("native-save", fields,
               failed ? DiagnosticSeverity::Error : DiagnosticSeverity::Activity);
    return nativeSaveResult();
}

NativeSaveResult ReadingBook::nativeSaveResult() const
{
    if (reconciliation.pending())
        return NativeSaveResult::conflict();
    return nativeWriteback;
}

QJsonObject ReadingBook::imageView(const QString &id) const
{
    for (const auto &value : imageViews) {
        const auto view = value.toObject();
        if (view.value("id").toString() == id)
            return view;
    }
    return {};
}

bool ReadingBook::rememberImageView(const QString &id, const QJsonObject &view)
{
    if (!validImageId(id) || !validImageView(view))
        return false;
    auto next = imageView(id);
    if (!next.isEmpty()) {
        bool same = true;
        for (const auto *key : { "zoom", "x", "y" })
            same = same && qAbs(next[key].toDouble() - view[key].toDouble()) < 1e-9;
        if (same)
            return false;
    } else if (view.value("zoom").toDouble() == 1) {
        return false;
    }
    for (int i = imageViews.size() - 1; i >= 0; --i)
        if (imageViews[i].toObject().value("id").toString() == id)
            imageViews.removeAt(i);
    if (view.value("zoom").toDouble() != 1) {
        if (next.isEmpty())
            next = view;
        next["id"] = id;
        for (const auto *key : { "zoom", "x", "y" })
            next[key] = view.value(key);
        imageViews.append(next);
        while (imageViews.size() > maxImageViews)
            imageViews.removeAt(0);
    }
    return true;
}
} // namespace kobalt
