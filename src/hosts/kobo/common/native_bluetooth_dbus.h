#pragma once
#include "native_wifi_power.h"
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusVariant>

namespace kobalt {
// Leave service startup to Nickel. On MediaTek firmware 4, starting Bluedroid
// here can send the adapter announcement before Nickel listens for it.
inline QDBusMessage bluetoothPowerRequest(const QString &service)
{
    auto request = QDBusMessage::createMethodCall(service, QStringLiteral("/org/bluez/hci0"),
                                                  QStringLiteral("org.freedesktop.DBus.Properties"),
                                                  QStringLiteral("Get"));
    request.setAutoStartService(false);
    request << QStringLiteral("org.bluez.Adapter1") << QStringLiteral("Powered");
    return request;
}

inline QDBusMessage bluetoothDevicesRequest(const QString &service)
{
    auto request = QDBusMessage::createMethodCall(
            service, QStringLiteral("/"), QStringLiteral("org.freedesktop.DBus.ObjectManager"),
            QStringLiteral("GetManagedObjects"));
    request.setAutoStartService(false);
    return request;
}

inline BluetoothPower adapterPower(const QDBusPendingReply<QDBusVariant> &reply)
{
    if (!reply.isError()) {
        const auto value = reply.value().variant();
        if (value.userType() != QMetaType::Bool)
            return BluetoothPower::Unknown;
        return value.toBool() ? BluetoothPower::On : BluetoothPower::Off;
    }
    // With activation disabled a stopped service can return NameHasNoOwner.
    // Qt 5.2 groups it with unrelated errors under QDBusError::Other.
    const auto error = reply.error();
    if (error.type() == QDBusError::ServiceUnknown || error.type() == QDBusError::UnknownObject
        || error.name() == QStringLiteral("org.freedesktop.DBus.Error.NameHasNoOwner"))
        return BluetoothPower::Off;
    return BluetoothPower::Unknown;
}
} // namespace kobalt
