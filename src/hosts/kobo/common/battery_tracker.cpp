#include "battery_tracker.h"

namespace kobalt::nickel {
namespace {
using Period = BatteryUsage::Period;
constexpr auto hour = BatteryUsage::hour;

bool powered(const NativeBatteryStatus &s)
{
    return s.charging || s.fullyCharged;
}

bool valid(const NativeBatteryStatus &s)
{
    return s.percent >= 0 && s.percent <= 100;
}

QJsonObject encode(const BatteryUsage &usage)
{
    QJsonObject fields;
    const auto period = [&](const char *name, Period p) {
        const auto key = QLatin1String(name);
        QJsonObject value;
        value["ms"] = double(p.milliseconds);
        value["points"] = p.points;
        fields[key] = value;
    };
    period("reading", usage.reading);
    period("home", usage.home);
    period("built_in_reader", usage.builtIn);
    period("store", usage.store);
    period("other", usage.other);
    period("standby", usage.standby);
    period("sleep", usage.sleep);
    fields["mixed_points"] = usage.mixedPoints;
    fields["charging_ms"] = double(usage.chargingMilliseconds);
    return fields;
}

} // namespace

void BatteryTracker::record(const Sample &sample, bool continuous)
{
    if (!valid(sample.battery) || sample.boot < 0)
        return;
    if (count && sample.boot < last.boot)
        count = next = 0;
    const bool sleeping = sample.state == State::Sleep;
    const bool wasSleeping = last.state == State::Sleep;
    // Persist the end of a flat line on shutdown without adding a sample
    // to every ordinary checkpoint.
    if (!sample.shutdown && continuous && sleeping == wasSleeping
        && powered(sample.battery) == powered(last.battery)
        && (sleeping || sample.battery.percent == last.battery.percent))
        return;
    using Interval = BatteryPoint::Interval;
    if (count == capacity)
        evicted = observations[next].sequence;
    observations[next] = { ++version,
                           sample.utc,
                           sample.battery.percent,
                           sample.state,
                           powered(sample.battery),
                           !continuous           ? Interval::Unknown
                                   : wasSleeping ? Interval::Sleep
                                                 : Interval::Awake };
    next = (next + 1) % capacity;
    if (count < capacity)
        ++count;
}

// Keep both low-water marks so switching to the percentage fallback never
// replays a whole discharge. A rebound on battery must not count twice.
double BatteryTracker::discharge(const Sample &sample, bool continuous)
{
    const auto &s = sample.battery;
    if (!continuous || powered(last.battery) || powered(s)) {
        gaugeLead = 0;
        unreliableGauge = false;
        low = valid(s) && !powered(s) ? s.percent : -1;
        lowCharge = low >= 0 ? sample.charge : Charge{};
        return 0;
    }
    const int whole = low < 0 ? 0 : qMax(0, low - s.percent);
    if (low < 0 || s.percent < low)
        low = s.percent;

    const auto charge = sample.charge;
    const bool comparable = charge.valid() && lowCharge.valid() && charge.full == lowCharge.full;
    if (!unreliableGauge && comparable && last.charge.valid()) {
        const double loss =
                100. * qMax<qint64>(0, lowCharge.remaining - charge.remaining) / charge.full;
        const double lead = gaugeLead + loss - whole;
        // A stuck counter can miss a series of single-point drops. Check
        // cumulative drift too. Retry a broken gauge after the next baseline.
        if (qAbs(lead) <= 2. && qAbs(loss - whole) <= 2. && (!whole || loss || lead > -1.)) {
            if (loss)
                lowCharge = charge;
            gaugeLead = lead;
            return loss;
        }
        unreliableGauge = true;
    }

    // Discount fractional drain already counted. If the driver has proved
    // unreliable, also recover any whole-percentage deficit it left behind.
    const auto loss = qMax(0., whole - (unreliableGauge ? gaugeLead : qMax(0., gaugeLead)));
    if (unreliableGauge || gaugeLead > 0.)
        gaugeLead = qMax(0., gaugeLead - whole);
    // A counter can rebound when it returns. Lower the previous minimum
    // by the drain counted during the gap before accepting a new minimum.
    if (loss && lowCharge.valid())
        lowCharge.remaining =
                qRound64(qMax(0., lowCharge.remaining - loss * lowCharge.full / 100.));
    if (charge.valid() && (!comparable || charge.remaining < lowCharge.remaining)) {
        // A lower counter after a gap sets the next minimum but contributes
        // no drain here. Only a different capacity starts a new baseline.
        if (!comparable)
            gaugeLead = qMax(0., gaugeLead);
        lowCharge = charge;
    }
    return loss;
}

void BatteryTracker::observe(const Sample &sample)
{
    if (firstBoot < 0 && sample.boot >= 0 && sample.utc >= 0) {
        firstBoot = sample.boot;
        firstUtc = sample.utc;
    }
    const auto before = last;
    const auto elapsed = sample.boot - before.boot;
    const auto awake = sample.monotonic - before.monotonic;
    const bool continuous = before.boot >= 0 && before.monotonic >= 0 && elapsed >= 0 && awake >= 0
            && awake <= elapsed + 1 && valid(before.battery) && valid(sample.battery);
    const auto wall = sample.utc - before.utc;
    const bool clockValid = before.utc >= 0 && (wall > 0 || (!wall && elapsed <= 1))
            && qAbs(wall - elapsed) <= 2000;
    record(sample, continuous && clockValid);
    const double loss = discharge(sample, continuous);
    last = sample;
    const auto &s = sample.battery;
    if (powered(s))
        cable = true;
    else if (cable && valid(s)) {
        current = {};
        unplugged = true;
        cable = false;
    }
    if (!continuous || powered(before.battery)) {
        sinceDrop = {};
        dropStartUtc = observedUntil = sample.utc;
        if (continuous && elapsed) {
            session.chargingMilliseconds += elapsed;
            ++version;
        }
        return;
    }

    BatteryUsage delta;
    if (before.state == State::Sleep) {
        // Explicit sleep owns the whole interval, including suspend under the cover.
        delta.sleep.milliseconds = elapsed;
    } else {
        auto &use = before.state == State::Reading || before.state == State::Kobalt ? delta.reading
                : before.state == State::Home                                       ? delta.home
                : before.state == State::BuiltIn                                    ? delta.builtIn
                : before.state == State::Store                                      ? delta.store
                                                                                    : delta.other;
        // The clocks can round a millisecond apart. No suspend hook is needed.
        const auto suspended = elapsed - awake > 1 ? elapsed - awake : 0;
        // The foreground screen stays visible in standby. Only the screen
        // participates in drain attribution, even when most time is suspended.
        use.milliseconds = elapsed;
        delta.standby.milliseconds = suspended;
    }
    // An unchanged reading (including a manual refresh or a wake) must not
    // erase earlier time that may have contributed to the next drop.
    sinceDrop.add(delta);
    const auto duration = sinceDrop.duration();
    if (elapsed || loss)
        ++version;
    // The clocks are sampled separately. A cached wake and the gauge drop
    // can share a UTC millisecond even if the boot clock advanced by one.
    if (clockValid) {
        const bool reading = before.state == State::Reading || before.state == State::BuiltIn;
        const double points = dropStartUtc < 0 ? 0 : loss;
        // Several gauge replies can cross a UTC hour before boot time ticks.
        // Spread the drop only up to the last interval we actually observed.
        if (elapsed && wall)
            observedUntil = sample.utc;
        updateHours(observedUntil, wall ? elapsed : 0, points ? observedUntil - dropStartUtc : 0,
                    points, reading);
    } else {
        // Keep elapsed activity time, but never spread a later drop across a clock correction.
        dropStartUtc = -1;
        observedUntil = sample.utc;
    }
    if (loss && !powered(s)) {
        delta.mixedPoints = loss;
        for (auto period : { &BatteryUsage::reading, &BatteryUsage::home, &BatteryUsage::builtIn,
                             &BatteryUsage::store, &BatteryUsage::other, &BatteryUsage::sleep }) {
            if (duration && duration - (sinceDrop.*period).milliseconds <= duration / 20) {
                (delta.*period).points = loss;
                delta.mixedPoints = 0;
                break;
            }
        }
    }
    if (loss || powered(s)) {
        sinceDrop = {};
        dropStartUtc = sample.utc;
    }
    current.add(delta);
    session.add(delta);
}

// Account for long sleeps when the next event arrives. No hourly timer.
void BatteryTracker::updateHours(qint64 end, qint64 observed, qint64 duration, double loss,
                                 bool reading)
{
    const auto span = loss ? duration : observed;
    const auto latest = expectedUtc() / hour * hour;
    const auto oldest = qMax<qint64>(0, end - (historyHours - 1) * hour);
    for (auto stop = end; stop > qMax(oldest, end - span);) {
        const auto index = (stop - 1) / hour;
        auto &bin = hours[index % hours.size()];
        const auto start = index * hour;
        const auto from = qMax(start, oldest);
        if (bin.start != start) {
            // Protect the forecast window from a bad date. Protecting all 90 days
            // would reject new hours after even a small forward correction.
            if (bin.observed && bin.start <= latest
                && bin.start > latest - BatteryUsage::retainedHours * hour) {
                stop = from;
                continue;
            }
            bin = { start, 0, 0, 0 };
        }
        changed[index % hours.size()] = version;
        const auto part =
                qMin(hour - bin.observed, qMax<qint64>(0, stop - qMax(from, end - observed)));
        bin.observed += part;
        // A page is still readable while the device suspends between turns.
        if (reading)
            bin.reading += part;
        // A delayed drop belongs to the interval since the last fall.
        if (loss && bin.observed)
            bin.points += double(loss) * (stop - qMax(from, end - duration)) / duration;
        stop = from;
    }
}

BatteryTracker::Snapshot BatteryTracker::snapshot(qint64 since) const
{
    Snapshot result{ session, {}, version };
    // Never age the database faster than the boot clock, which includes
    // suspend. Keep all dirty hours even if the wall clock moved backwards.
    result.usage.until = qMin(last.utc, expectedUtc());
    // A delayed drop can change the attribution of several earlier hours.
    for (int i = 0; i < historyHours; ++i)
        if (changed[i] > since && hours[i].observed)
            result.usage.hours.append(hours[i]);
    for (int i = 0; i < count; ++i) {
        const auto &observation = observations[(next + capacity - count + i) % capacity];
        if (observation.sequence > since && observation.utc >= 0) {
            result.samples.append(observation);
            if (i == 0 && evicted > since)
                result.samples.last().preceding = BatteryPoint::Interval::Unknown;
        }
    }
    return result;
}

BatteryUsage BatteryTracker::sessionUsage() const
{
    auto result = session;
    result.until = last.utc;
    // Keep the latest observed hours, like the database. A charging gap at
    // the window boundary needs an older reading to prove the full period elapsed.
    const auto newest = last.utc / hour;
    const auto oldest = qMax<qint64>(0, newest - historyHours + 1);
    for (auto index = newest; index >= oldest && result.hours.size() < BatteryUsage::retainedHours;
         --index) {
        const auto &bin = hours[index % hours.size()];
        if (bin.observed && bin.start == index * hour && bin.start <= last.utc)
            result.hours.append(bin);
    }
    return result;
}

void BatteryTracker::observeUsb(const Sample &sample)
{
    // Nickel still reports power while the computer owns storage. Keep the
    // charging segment through unplug, but never infer drain across export.
    if (powered(sample.battery) || powered(last.battery))
        observe(sample);
    if (powered(sample.battery))
        return;
    last = { {}, -1, -1, State::Other };
    sinceDrop = {};
    low = -1;
    cable = true;
}

BatteryReport BatteryTracker::report() const
{
    const auto &s = last.battery;
    BatteryReport result{ valid(s) ? s.percent : -1,
                          s.charging,
                          s.fullyCharged,
                          unplugged,
                          current,
                          sessionUsage(),
                          {} };
    result.timeline.reserve(count + 1);
    for (int i = 0; i < count; ++i) {
        const auto &point = observations[(next + capacity - count + i) % capacity];
        if (point.utc >= 0)
            result.timeline.append(
                    BatteryPoint{ point.utc, point.percent, point.preceding, point.charging });
    }
    // After wrap, the saved prefix need not end at the evicted predecessor.
    if (!result.timeline.isEmpty())
        result.timeline.first().preceding = BatteryPoint::Interval::Unknown;
    if (!result.timeline.isEmpty() && valid(s) && last.utc > result.timeline.last().utc)
        result.timeline.append(BatteryPoint{ last.utc, s.percent,
                                             last.state == State::Sleep
                                                     ? BatteryPoint::Interval::Sleep
                                                     : BatteryPoint::Interval::Awake,
                                             powered(s) });
    return result;
}

QJsonObject BatteryTracker::diagnosticFields() const
{
    auto fields = encode(session);
    fields["percent"] = last.battery.percent;
    fields["charging"] = last.battery.charging;
    fields["fully_charged"] = last.battery.fullyCharged;
    return fields;
}

} // namespace kobalt::nickel
