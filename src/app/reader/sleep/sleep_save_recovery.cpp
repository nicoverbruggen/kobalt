#include "sleep_save_recovery.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include "support/main_thread.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPointer>
#include <QTimer>
#include <utility>

namespace kobalt::reader {
SleepSaveRecovery::SleepSaveRecovery(ReadingBook &book, std::function<void()> attention)
    : book(book), attention(std::move(attention))
{
}

quint64 SleepSaveRecovery::begin()
{
    phase = Phase::Draining;
    sleepPosition = book.session()->state().value("position").toString();
    return ++generation;
}

SleepSaveRecovery::Write SleepSaveRecovery::saveNativeProgress(Context context)
{
    // Nickel's Volume API runs here only at lifecycle boundaries.
    mainthread::AllowBlocking allow("native progress");
    auto *session = book.session();
    if (!book.canWriteNative() || session->image().isNull() || !session->error().isEmpty()
        || !context.canSavePosition) {
        return Write::Done;
    }
    const auto anchor = session->state().value("position").toString();
    if (anchor.isEmpty()
        || (anchor == savedNativeAnchor && session->page() == savedNativePage
            && session->pages() == savedNativePages
            && session->statsPercent(context.wholeVolume) == savedNativePercent)) {
        return Write::Done;
    }
    QString error;
    const auto location = session->savedNativePosition(&error);
    const auto result = book.writeNative(location, error, context.wholeVolume);
    if (result.status() == NativeSaveResult::Status::Conflict) {
        return Write::Done;
    }
    book.queueCheckpoint();
    if (result.saved()) {
        savedNativeAnchor = anchor;
        savedNativePage = session->page();
        savedNativePages = session->pages();
        savedNativePercent = session->statsPercent(context.wholeVolume);
    }
    return result.status() == NativeSaveResult::Status::BusyBeforeWrite ? Write::Retry
                                                                        : Write::Done;
}

bool SleepSaveRecovery::save(quint64 request, const std::function<Context()> &context)
{
    QPointer<SleepSaveRecovery> guard(this);
    mainthread::blocking("native sleep save");
    constexpr qint64 budget = 2500;
    QElapsedTimer deadline;
    deadline.start();
    for (;;) {
        const auto state = context();
        if (!state.sleeping || !current(request))
            return false;
        // Retry only when this attempt found the database busy before writing.
        if (saveNativeProgress(state) == Write::Done)
            break;
        const auto remaining = budget - deadline.elapsed();
        if (remaining <= 0)
            break;
        QEventLoop retry;
        QTimer::singleShot(int(qMin<qint64>(remaining, 100)), &retry, &QEventLoop::quit);
        connect(this, &QObject::destroyed, &retry, &QEventLoop::quit);
        retry.exec(QEventLoop::ExcludeUserInputEvents);
        if (!guard || !current(request))
            return false;
    }
    // A position write ends the native reading session. When the position
    // was unchanged the drain ends it in a separate transaction.
    mainthread::AllowBlocking allow("native progress");
    drain(request);
    return guard && current(request) && context().sleeping;
}

void SleepSaveRecovery::drain(quint64 request)
{
    book.drainReadingSave([guard = QPointer<SleepSaveRecovery>(this),
                           request](NativeActivityResult result) {
        if (!guard || !guard->current(request) || guard->phase != Phase::Draining)
            return;
        guard->phase = result == NativeActivityResult::Failed ? Phase::RetryDue : Phase::Idle;
        if (guard->pending())
            guard->attention();
    });
}

void SleepSaveRecovery::wake()
{
    wakeEpoch = book.advancePositionSaveEpoch();
}

bool SleepSaveRecovery::positionSaved(const QString &position, quint64 epoch)
{
    if (phase == Phase::Idle || epoch != wakeEpoch || position.isEmpty()
        || position == sleepPosition)
        return false;
    // The new position supersedes the warning. Nickel still owns any unsaved
    // reading time and the completion of a write already in progress.
    return std::exchange(phase, Phase::Idle) == Phase::Failed;
}

bool SleepSaveRecovery::startBackgroundRetry()
{
    if (phase != Phase::RetryDue)
        return false;
    phase = Phase::Retrying;
    book.retryFailedReadingSave(
            [guard = QPointer<SleepSaveRecovery>(this),
             request = generation](NativeActivityResult result) {
                if (!guard || !guard->current(request) || guard->phase != Phase::Retrying)
                    return;
                guard->phase = result == NativeActivityResult::Failed ? Phase::Failed : Phase::Idle;
                if (guard->pending())
                    guard->attention();
            },
            ReadingSaveRetry::Background);
    return true;
}

void SleepSaveRecovery::retry(std::function<void(bool)> finished)
{
    if (phase != Phase::Failed)
        return;
    book.retryFailedReadingSave([guard = QPointer<SleepSaveRecovery>(this), request = generation,
                                 finished = std::move(finished)](NativeActivityResult result) {
        if (guard && guard->current(request) && guard->phase == Phase::Failed)
            finished(result != NativeActivityResult::Failed);
    });
}
} // namespace kobalt::reader
