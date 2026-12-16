#pragma once
#include "hosts/kobo/common/native_wifi_power.h"
#include <QObject>
#include <functional>

namespace kobalt {
namespace nickel {
struct WifiIdleState
{
    qint64 wifiMs = 0;
    qint64 bluetoothMs = 0;
    QString blocker;

    bool eligible() const;
};

// The callbacks keep firmware layout access separate from retry ownership.
struct WifiIdleBindings
{
    std::function<qint64()> clock;
    std::function<bool(bool ignoreBluetooth)> predicate;
    std::function<bool(WifiIdleState &)> idleState;
    std::function<void(QObject *, std::function<void(BluetoothPower)>)> query;
    std::function<void()> retry;
};

class WifiIdleCorrection final : public QObject
{
    Q_OBJECT
public:
    WifiIdleCorrection(QObject *watchdog, WifiIdleBindings bindings);
    bool evaluate();

public slots:
    void invalidate();
    void radioChanged();

private:
    bool mayCorrect();
    void retained(const QString &reason);
    WifiIdleState previous;
    bool havePrevious = false;
    QString lastRetention;
    WifiIdleBindings bindings;
    qint64 radioChangedAt;
    quint64 generation = 0;
    bool pending = false;
    bool retrying = false;
};

bool installInlineIdle();
void evaluateInlineIdle(QObject *, int, void (*)(QObject *, int));
extern void (*nativeAttempt)(QObject *);
extern bool (*nativeWirelessIdlePredicate)(QObject *);
} // namespace nickel
} // namespace kobalt

extern "C" __attribute__((visibility("default"))) bool
kobalt_wireless_idle_predicate(QObject *watchdog);

extern "C" void kobalt_wifi_attempt(QObject *watchdog);
