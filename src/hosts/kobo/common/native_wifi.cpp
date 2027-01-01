#include "native_ui.h"
#include "native_network_state.h"
#include "platform/api/reader_host_services.h"
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <cmath>
#include <dlfcn.h>

namespace kobalt {
QString nickel::transferWifiAddress()
{
    const auto instance = symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
    const auto up = symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
    auto *manager = instance ? instance() : nullptr;
    if (!manager || !up || !up(manager))
        return {};
    for (const auto &interface : QNetworkInterface::allInterfaces()) {
        const auto ip = localAddress(interface);
        if (ip.isNull())
            continue;
        // Qt 5.2 has no interface type. Older wireless drivers can use an
        // Ethernet-style name. Check the kernel's wireless marker for those.
        const auto name = interface.name();
        if (name.startsWith(QLatin1String("wlan"))
            || QFileInfo::exists(QStringLiteral("/sys/class/net/") + name + "/wireless"))
            return ip.toString();
    }
    return {};
}

namespace {
class WifiObserver final : public QObject
{
    Q_OBJECT
public:
    WifiObserver(QObject *context, std::function<void(WifiStatus)> notify)
        : QObject(context), changed(std::move(notify))
    {
        const auto instance = reinterpret_cast<QObject *(*)()>(
                dlsym(RTLD_DEFAULT, "_ZN15WirelessManager14sharedInstanceEv"));
        up = reinterpret_cast<bool (*)(QObject *)>(
                dlsym(RTLD_DEFAULT, "_ZNK15WirelessManager2upEv"));
        if (instance && up)
            manager = instance();
        if (manager) {
            state.enabled = up(manager);
            // Only the reader needs an interface lookup and signal strength.
            if (changed)
                state.connected = state.enabled && nickel::usableLocalNetwork();
            connect(manager, SIGNAL(wifiEnabled(bool)), this, SLOT(enabled(bool)));
            connect(manager, SIGNAL(networkConnected()), this, SLOT(connected()));
            connect(manager, SIGNAL(networkDisconnected()), this, SLOT(disconnected()));
            if (changed)
                connect(manager, SIGNAL(linkQualityForConnectedNetwork(double)), this,
                        SLOT(quality(double)));
            connect(manager, &QObject::destroyed, this, [this] {
                state = {};
                publish();
            });
        }
        publish();
    }

    void snapshot(QJsonObject &fields) const
    {
        fields["wifi_enabled"] = manager ? QJsonValue(state.enabled) : QJsonValue();
        fields["wifi_connected"] = manager && (!state.enabled || connectionKnown)
                ? QJsonValue(state.connected)
                : QJsonValue();
    }

private slots:

    void enabled(bool value)
    {
        state.enabled = value;
        if (!value) {
            connectionKnown = false;
            state.connected = false;
            state.strength = -1;
        }
        publish();
    }

    void connected()
    {
        connectionKnown = true;
        state.enabled = manager && up(manager);
        state.connected = state.enabled;
        state.strength = -1;
        publish();
    }

    void disconnected()
    {
        connectionKnown = true;
        state.enabled = manager && up(manager);
        state.connected = false;
        state.strength = -1;
        publish();
    }

    void quality(double value)
    {
        if (!manager || !up(manager) || !std::isfinite(value))
            return;
        state.enabled = true;
        state.connected = state.connected || nickel::usableLocalNetwork();
        state.strength = state.connected ? qRound(qBound(0.0, value, 1.0) * 4) : -1;
        publish();
    }

private:
    void publish()
    {
        // Nickel can destroy the manager after Qt has shut down the widget
        // system. The reader may still be subscribed at that point.
        if (QCoreApplication::closingDown())
            return;
        if (changed) {
            changed(state);
            return;
        }
        QJsonObject fields;
        snapshot(fields);
        if (fields != previous) {
            previous = fields;
            diagnostic("wifi-state", fields, false);
        }
    }

    QPointer<QObject> manager;
    bool (*up)(QObject *) = nullptr;
    WifiStatus state;
    bool connectionKnown = false;
    QJsonObject previous;
    std::function<void(WifiStatus)> changed;
};
} // namespace

std::function<void(QJsonObject &)> observeWifiDiagnostics(QObject *context)
{
    QPointer<WifiObserver> observer = new WifiObserver(context, {});
    return [observer](QJsonObject &fields) {
        if (observer)
            observer->snapshot(fields);
    };
}

void observeNativeWifi(QObject *context, std::function<void(WifiStatus)> changed)
{
    new WifiObserver(context, std::move(changed));
}

void nickel::observeTransferWifi(QObject *owner, std::function<void(bool)> changed)
{
    observeNativeWifi(owner, [changed, initial = true](WifiStatus state) mutable {
        if (initial) {
            initial = false;
            return;
        }
        changed(state.enabled && state.connected);
    });
}
} // namespace kobalt

#include "native_wifi.moc"
