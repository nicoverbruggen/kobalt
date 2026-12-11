#include "network.h"
#include "support/main_thread.h"
#include <QDeadlineTimer>
#include <QNetworkInterface>
#include <QThreadPool>
#include <atomic>
#include <utility>

namespace kobalt::kindle {
bool wifiConnected()
{
    // The status bar samples LIPC every 15 seconds. At sleep the reader needs
    // the current link and an address, including for a server on the LAN.
    const auto wifi = QNetworkInterface::interfaceFromName(QStringLiteral("wlan0"));
    if (!wifi.flags().testFlag(QNetworkInterface::IsRunning))
        return false;
    for (const auto &entry : wifi.addressEntries())
        if (entry.ip().isGlobal())
            return true;
    return false;
}

namespace {
// Serialize enable and restore, including when a book closes during a write.
// Queued restores outlive the controller that requested them.
struct Radio
{
    Radio() { worker.setMaxThreadCount(1); }

    Properties::Commands commands;
    std::function<bool()> connected;
    int silentUsers = 0;
    std::atomic<bool> restore{ false };
    std::atomic<int> releasesPending{ 0 };
    // The host keeps the factory for the window's lifetime. Destroy the pool
    // first so pending restores finish before its firmware state goes away.
    QThreadPool worker;
};

const Property enable{ QStringLiteral("com.lab126.wifid"), QStringLiteral("enable") };
const Property wireless{ QStringLiteral("com.lab126.cmd"), QStringLiteral("wirelessEnable") };

struct Attempt
{
    std::atomic<bool> cancelled{ false };
    std::atomic<bool> prepared{ false };
    std::atomic<bool> failed{ false };
};

class Network final : public SyncNetwork
{
public:
    Network(std::shared_ptr<Radio> radio, int timeoutMs)
        : radio(std::move(radio)), timeoutMs(timeoutMs)
    {
        timer.setInterval(250);
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] {
            const bool ready = attempt->prepared && connected();
            if (ready || attempt->failed || deadline.hasExpired()) {
                auto done = std::move(finished);
                cancel();
                done(ready);
            }
        });
    }

    ~Network() override
    {
        cancel();
        release();
    }

    bool connected() const override
    {
        // A final sync cannot acquire a connection. Do not send it over a
        // radio we have already queued to turn off.
        return !(radio->releasesPending && radio->restore) && radio->connected();
    }

    void prepare(bool interactive, std::function<void(bool)> done) override
    {
        cancel();
        release();
        silent = !interactive;
        if (silent)
            ++radio->silentUsers;
        // An established link can start the exchange on this event loop turn.
        // A pending restore must finish before we trust that link again.
        if (!radio->releasesPending && radio->connected()) {
            if (interactive)
                radio->worker.start([radio = radio.get()] { radio->restore = false; });
            done(true);
            return;
        }

        finished = std::move(done);
        attempt = std::make_shared<Attempt>();
        deadline = QDeadlineTimer(timeoutMs);
        radio->worker.start([radio = radio.get(), attempt = attempt, interactive] {
            if (attempt->cancelled)
                return;
            if (interactive)
                radio->restore = false;
            mainthread::blocking("Kindle Wi-Fi preparation");
            Properties properties(radio->commands);
            const auto enabled = properties.readNow(enable, properties.timeout());
            if (enabled.ok && enabled.value == "0") {
                const auto allowed = properties.readNow(wireless, properties.timeout());
                if (!allowed.ok || allowed.value != "1" || attempt->cancelled) {
                    attempt->failed = true;
                    return;
                }
                // A timed-out setter may already have reached wifid.
                radio->restore = !interactive;
                if (!properties.write(enable, 1, properties.timeout())) {
                    attempt->failed = true;
                    return;
                }
            } else if (!enabled.ok || enabled.value != "1") {
                attempt->failed = true;
                return;
            }
            attempt->prepared = true;
        });
        timer.start();
    }

    void cancel() override
    {
        timer.stop();
        if (attempt)
            attempt->cancelled = true;
        finished = {};
    }

    void release() override
    {
        if (!std::exchange(silent, false) || --radio->silentUsers)
            return;
        ++radio->releasesPending;
        radio->worker.start([radio = radio.get()] {
            if (radio->restore) {
                mainthread::blocking("Kindle Wi-Fi restore");
                Properties properties(radio->commands);
                if (properties.write(enable, 0, properties.timeout())) {
                    radio->restore = false;
                } else {
                    // A missing acknowledgement can mean the write succeeded.
                    // Retry once if the radio is still on. Keep ownership on
                    // failure so a later release can finish the restore.
                    const auto actual = properties.readNow(enable, properties.timeout());
                    if (actual.ok
                        && (actual.value == "0"
                            || (actual.value == "1"
                                && properties.write(enable, 0, properties.timeout()))))
                        radio->restore = false;
                    else
                        qWarning("Kindle Wi-Fi restore failed");
                }
            }
            --radio->releasesPending;
        });
    }

private:
    std::shared_ptr<Radio> radio;
    const int timeoutMs;
    std::shared_ptr<Attempt> attempt;
    std::function<void(bool)> finished;
    QTimer timer;
    QDeadlineTimer deadline;
    bool silent = false;
};
} // namespace

NetworkFactories networkFactories(Properties::Commands commands, std::function<bool()> connected)
{
    auto radio = std::make_shared<Radio>();
    radio->commands = std::move(commands);
    radio->connected = std::move(connected);
    // Both controllers share ownership of the radio. A dictionary download can
    // wait for a cold connection without extending the KOSync wake deadline.
    return { [radio] { return std::make_unique<Network>(radio, 10000); },
             [radio] { return std::make_unique<Network>(radio, 30000); } };
}
} // namespace kobalt::kindle
