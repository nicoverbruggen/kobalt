#include "sleep_save_recovery.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include <QPointer>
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
