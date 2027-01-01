#pragma once
#include <QAbstractSocket>
#include <QHostAddress>
#include <QNetworkInterface>
#include <functional>

namespace kobalt {
namespace nickel {
inline bool usableLocalAddress(const QHostAddress &ip)
{
    const auto value = ip.toIPv4Address();
    return ip.protocol() == QAbstractSocket::IPv4Protocol && value && !ip.isLoopback()
            && (value & 0xffff0000u) != 0xa9fe0000u;
}

inline QHostAddress localAddress(const QNetworkInterface &interface)
{
    const auto flags = interface.flags();
    if ((flags & QNetworkInterface::IsUp) && (flags & QNetworkInterface::IsRunning)
        && !(flags & QNetworkInterface::IsLoopBack)) {
        for (const auto &entry : interface.addressEntries())
            if (usableLocalAddress(entry.ip()))
                return entry.ip();
    }
    return {};
}

inline bool usableLocalNetwork()
{
    for (const auto &interface : QNetworkInterface::allInterfaces())
        if (!localAddress(interface).isNull())
            return true;
    return false;
}

// Unlike an outbound connection, a listener needs the Wi-Fi address itself.
// Never offer a USB or loopback address, even while the radio is up.
QString transferWifiAddress();
// The menu takes its initial snapshot when opened. Subsequent radio changes
// can disable the action even before the kernel releases the old address.
void observeTransferWifi(QObject *owner, std::function<void(bool)> changed);
} // namespace nickel
} // namespace kobalt
