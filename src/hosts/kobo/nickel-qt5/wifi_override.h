#pragma once
#include "storage/record_writer.h"
#include <QtGlobal>
#include <atomic>
#include <memory>
#include <functional>
#include <utility>

namespace kobalt::nickel_qt5 {
class WifiOverride
{
public:
    WifiOverride(std::function<quint64()> generation, std::function<bool()> read)
        : generation(std::move(generation)), read(std::move(read))
    {
    }

    // Each refresh owns its result. A late reply from before USB or an older
    // request cannot grant permission to turn off the radio.
    void refresh()
    {
        storageGeneration = generation();
        blocked = std::make_shared<std::atomic_bool>(true);
        if (!storageGeneration)
            return;
        writer.tryPost(
                [stamp = storageGeneration, current = generation, read = read, result = blocked] {
                    if (stamp != current())
                        return false;
                    result->store(read());
                    return true;
                });
    }

    bool keepOn() const
    {
        return !storageGeneration || storageGeneration != generation() || blocked->load();
    }

private:
    const std::function<quint64()> generation;
    const std::function<bool()> read;
    quint64 storageGeneration = 0;
    std::shared_ptr<std::atomic_bool> blocked;
    storage::RecordWriter writer;
};
} // namespace kobalt::nickel_qt5
