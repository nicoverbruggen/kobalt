#pragma once

namespace kobalt {
namespace nickel {
// The foreground book owns one request, including while it opens. The
// retained session and a background preload must not keep cores online.
class ReadingCpus
{
public:
    ReadingCpus() = default;
    ReadingCpus(const ReadingCpus &) = delete;
    ReadingCpus &operator=(const ReadingCpus &) = delete;

    ~ReadingCpus() { release(); }

    void acquire()
    {
        if (!active)
            active = post(requestedCores());
    }

    void release()
    {
        if (active) {
            active = false;
            post(-1);
        }
    }

private:
    static int requestedCores();
    static bool post(int cores);
    bool active = false;
};
} // namespace nickel
} // namespace kobalt
