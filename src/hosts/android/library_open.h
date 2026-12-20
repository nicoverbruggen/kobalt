#pragma once
#include <QString>
#include <utility>

namespace kobalt::android {
// Copy results can arrive after a different Library request or an external open.
class LibraryOpen
{
public:
    struct Selection
    {
        QString key, position;
        QString fingerprint{};
    };

    qint64 begin(QString key, QString position, QString fingerprint = {})
    {
        requested = { std::move(key), std::move(position), std::move(fingerprint) };
        return ++generation;
    }

    Selection complete(qint64 request)
    {
        if (request != generation)
            return {};
        return std::exchange(requested, {});
    }

    void cancel() { requested = {}; }

    enum class Back { CancelCopy, CloseReader, Exit };

    Back back(bool readerIdle, bool opening)
    {
        // The provider can still be copying while the reader is idle.
        if (!requested.key.isEmpty()) {
            cancel();
            return Back::CancelCopy;
        }
        // A direct launch can still be waiting for its first paint.
        return readerIdle && !opening ? Back::Exit : Back::CloseReader;
    }

private:
    Selection requested;
    qint64 generation = 0;
};
} // namespace kobalt::android
