#pragma once
#include "native_ui.h"
#include "platform/api/battery_usage.h"
#include <QJsonObject>
#include <array>

namespace kobalt::nickel {
// GUI thread only. No timer, storage, logging or work on the standby path.
class BatteryTracker
{
public:
    enum class State { Reading, Kobalt, Home, BuiltIn, Store, Other, Sleep };

    struct Charge
    {
        qint64 remaining = -1;
        qint64 full = 0;

        bool valid() const { return full > 0 && remaining >= 0 && remaining <= full; }
    };

    struct Sample
    {
        NativeBatteryStatus battery;
        qint64 boot, monotonic;
        State state;
        qint64 utc = -1;
        Charge charge{};
        bool shutdown = false;
    };

    struct Observation
    {
        qint64 sequence, utc;
        int percent;
        State state;
        bool charging;
        BatteryPoint::Interval preceding;
    };

    struct Snapshot
    {
        BatteryUsage usage;
        QVector<Observation> samples;
        qint64 revision = 0;
    };

    static constexpr int historyHours = 90 * 24 + 1;
    // Totals are absolute. Copy only hours and graph points changed since the last commit.
    Snapshot snapshot(qint64 since = 0) const;

    qint64 revision() const { return version; }

    void observe(const Sample &sample);

    NativeBatteryStatus lastStatus() const { return last.battery; }

    const Sample &lastSample() const { return last; }

    void observeUsb(const Sample &sample);
    BatteryReport report() const;

    BatteryUsage sessionUsage() const;

    QJsonObject diagnosticFields() const;

private:
    Sample last{ {}, -1, -1, State::Other };
    // The wall clock can jump forward. Bound retention by elapsed boot time.
    qint64 firstBoot = -1, firstUtc = -1;

    qint64 expectedUtc() const
    {
        return firstBoot >= 0 && last.boot >= firstBoot ? firstUtc + (last.boot - firstBoot) : -1;
    }

    qint64 dropStartUtc = -1, observedUntil = -1;
    int low = -1;
    Charge lowCharge;
    double gaugeLead = 0;
    bool unreliableGauge = false;
    double discharge(const Sample &sample, bool continuous);
    bool unplugged = false, cable = false;
    BatteryUsage current, session, sinceDrop;
    std::array<BatteryUsage::Hour, historyHours> hours{};
    std::array<qint64, historyHours> changed{};
    void updateHours(qint64 end, qint64 observed, qint64 duration, double loss, bool reading);
    // Keep only changes. Repeated notifications cannot evict the earlier levels.
    static constexpr int capacity = 256;
    std::array<Observation, capacity> observations{};
    qint64 version = 0, evicted = 0;
    int next = 0, count = 0;
    void record(const Sample &sample, bool continuous);
};

} // namespace kobalt::nickel
