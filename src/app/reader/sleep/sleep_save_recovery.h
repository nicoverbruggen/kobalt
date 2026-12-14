#pragma once
#include <QObject>
#include <QString>
#include <functional>

namespace kobalt {
class ReadingBook;

namespace reader {
// One sleep save per open book. A reply can arrive after wake, after a newer
// checkpoint, or even during the next sleep.
class SleepSaveRecovery final : public QObject
{
public:
    SleepSaveRecovery(ReadingBook &book, std::function<void()> attention);
    quint64 begin();

    struct Context
    {
        bool sleeping;
        bool canSavePosition;
        bool wholeVolume;
    };

    // False if a wake, close or newer sleep interrupted this request.
    bool save(quint64 request, const std::function<Context()> &context);

    void invalidateNativePosition() { savedNativeAnchor.clear(); }

    void wake();
    // A newer save also retires a pending retry. Return true only to dismiss a warning.
    bool positionSaved(const QString &position, quint64 epoch);

    bool pending() const { return phase == Phase::RetryDue || phase == Phase::Failed; }

    bool startBackgroundRetry();
    void retry(std::function<void(bool)> finished);

    void dismiss() { phase = Phase::Idle; }

private:
    bool current(quint64 request) const { return request == generation; }

    enum class Write { Done, Retry };
    Write saveNativeProgress(Context context);
    void drain(quint64 request);
    QString savedNativeAnchor;
    int savedNativePage = -1, savedNativePages = -1, savedNativePercent = -1;

    enum class Phase { Idle, Draining, RetryDue, Retrying, Failed };
    ReadingBook &book;
    std::function<void()> attention;
    Phase phase = Phase::Idle;
    quint64 generation = 0, wakeEpoch = 0;
    QString sleepPosition;
};
} // namespace reader
} // namespace kobalt
