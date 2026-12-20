#include "reading_bridge.h"
#include "progress_policy.h"
#include "native_progress.h"
#include "native_reading_session.h"
#include "native_lifecycle.h"

namespace kobalt::nickel {
namespace {
class Bridge final : public ReadingBridge
{
public:
    Bridge(QString identity, std::unique_ptr<NativeProgress> progress, bool koboCloud)
        : progress_(std::move(progress)),
          allowUnmapped_(nickel::allowsUnmappedPosition(identity)),
          syncPolicy_(nickel::nativeSyncPolicy(identity, koboCloud)),
          reading_(std::move(identity))
    {
        reading_.estimatesChanged = [this] {
            if (estimatesChanged) {
                estimatesChanged();
            }
        };
    }

    bool deviceTransition() const override { return progress_->deviceTransition(); }

    bool writable() const override
    {
        return NativeLifecycle::nativeProgressSaveAllowed() && !progress_->deviceTransition();
    }

    ProgressReconciler::Normalization positionNormalization() const override
    {
        return acceptsPositionNormalization;
    }

    bool allowsUnmappedPosition() const override { return allowUnmapped_; }

    NativeSyncPolicy nativeSyncPolicy() const override { return syncPolicy_; }

    void requestBookmark(std::function<void(const ReadingProgress &)> receive) override
    {
        progress_->requestBookmark(std::move(receive));
    }

    ReadingProgress read(QString *error) const override { return progress_->read(error); }

    bool poll(bool requested, ReadingProgress &result) override
    {
        return progress_->poll(requested, result);
    }

    bool takeChange() override { return progress_->takeChange(); }

    bool signalsChanges() const override { return progress_->signalsChanges(); }

    NativeSaveResult write(const ReadingProgress &expected, const QString &location, double percent,
                           bool finished, const ReadingActivity &activity) override
    {
        ReadingEstimates estimates;
        const bool available = reading_.estimates(activity, &estimates);
        // The session ends, and its reading time is saved, in this transaction.
        NativeProgressExtra extra;
        extra.apply = [this](void *volume) { reading_.endIn(volume); };
        const auto result = progress_->write(expected, location, percent, finished,
                                             available ? &estimates : nullptr, &activity, &extra);
        reading_.saved(extra.committed);
        // A write that failed before it could end the session, such as on a
        // busy database or a conflict, ends it now, so the time spent on the
        // error or the choice is not counted. The next save adds the seconds.
        if (!extra.committed)
            reading_.endSession();
        return result;
    }

    NativeActivityResult markReading() override
    {
        return progress_->markReading() ? NativeActivityResult::Completed
                                        : NativeActivityResult::Failed;
    }

    void markRecent() override { progress_->markRecent(); }

    void observeReading(const ReadingActivity &activity) override
    {
        useRecord();
        reading_.start(activity);
        reading_.page(activity);
    }

    bool estimates(const ReadingActivity &activity, ReadingEstimates *result) override
    {
        return reading_.estimates(activity, result);
    }

    void minuteTick() override { reading_.minuteTick(); }

    void stopReading(const ReadingActivity &activity) override
    {
        useRecord();
        if (!activity.position.isEmpty() && activity.pages > 0 && activity.page >= 0)
            reading_.page(activity);
        reading_.stop();
    }

    void stopReading() override { reading_.stop(); }

    void finishReading(std::function<void(NativeActivityResult)> done) override
    {
        reading_.finish([done = std::move(done)](bool saved) {
            done(saved ? NativeActivityResult::Completed : NativeActivityResult::Failed);
        });
    }

    void retryFailedReadingSave(std::function<void(NativeActivityResult)> done,
                                ReadingSaveRetry mode) override
    {
        if (!done)
            return;
        reading_.retryFailedSave(
                [done = std::move(done)](bool saved) {
                    done(saved ? NativeActivityResult::Completed : NativeActivityResult::Failed);
                },
                mode == ReadingSaveRetry::Explicit);
    }

private:
    // Page events keep one lookup of Nickel's record until Nickel signals a
    // sync, an account update or the end of a USB session. Without those
    // signals every page event looks the record up.
    void useRecord() { reading_.useRecord(progress_->signalsChanges(), progress_->changes()); }

    std::unique_ptr<NativeProgress> progress_;
    const bool allowUnmapped_;
    const NativeSyncPolicy syncPolicy_;
    NativeReadingSession reading_;
};
} // namespace

std::unique_ptr<ReadingBridge>
makeReadingBridge(QString identity, std::unique_ptr<NativeProgress> progress, bool koboCloud)
{
    if (!progress)
        return {};
    return std::make_unique<Bridge>(std::move(identity), std::move(progress), koboCloud);
}
} // namespace kobalt::nickel
