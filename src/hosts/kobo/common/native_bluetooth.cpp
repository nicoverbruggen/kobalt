#include "native_ui.h"
#include "native_wifi_power.h"
#include "platform/api/reader_host_services.h"
#include "support/diagnostics.h"
#include <QDBusArgument>
#include <QDBusError>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <dlfcn.h>
#include <utility>

namespace kobalt {
namespace {
QString bluetoothServiceName()
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (qgetenv("PLATFORM") == "mt8113t-ntx")
        return QStringLiteral("com.kobo.mtk.bluedroid");
#endif
    return QStringLiteral("org.bluez");
}

BluetoothPower adapterPower(const QDBusPendingReply<QDBusVariant> &reply)
{
    if (!reply.isError()) {
        const auto value = reply.value().variant();
        if (value.userType() != QMetaType::Bool)
            return BluetoothPower::Unknown;
        return value.toBool() ? BluetoothPower::On : BluetoothPower::Off;
    }
    // A stopped stack or a missing adapter cannot be powered. A timeout
    // or another error leaves the state unknown.
    const auto type = reply.error().type();
    return type == QDBusError::ServiceUnknown || type == QDBusError::UnknownObject
            ? BluetoothPower::Off
            : BluetoothPower::Unknown;
}

QString deviceInterface()
{
    return QStringLiteral("org.bluez.Device1");
}

bool connectedProperty(const QVariantMap &properties)
{
    return properties.value(QStringLiteral("Connected")).toBool();
}

// D-Bus maps arrive as QDBusArgument. Read the nested ones by hand: Qt 5.2
// has no metatypes for maps of maps.
QDBusArgument dbusArgument(const QVariant &value)
{
    return qvariant_cast<QDBusArgument>(value);
}

// a{sa{sv}}: an object's interfaces with their properties.
QMap<QString, QVariantMap> interfaces(const QDBusArgument &argument)
{
    QMap<QString, QVariantMap> result;
    argument.beginMap();
    while (!argument.atEnd()) {
        QString name;
        QVariantMap properties;
        argument.beginMapEntry();
        argument >> name >> properties;
        argument.endMapEntry();
        result.insert(name, properties);
    }
    argument.endMap();
    return result;
}

// a{oa{sa{sv}}}, the reply of ObjectManager.GetManagedObjects: the paths
// of the connected devices.
QSet<QString> connectedDevices(const QDBusArgument &argument)
{
    QSet<QString> result;
    argument.beginMap();
    while (!argument.atEnd()) {
        QDBusObjectPath path;
        argument.beginMapEntry();
        argument >> path;
        if (connectedProperty(interfaces(argument).value(deviceInterface())))
            result.insert(path.path());
        argument.endMapEntry();
    }
    argument.endMap();
    return result;
}

// Follows the adapter's power and its connected devices. Nickel tracks
// devices through the same Bluetooth service: its BlueZ interface on
// firmware 6, and Kobo's Bluedroid service with the same object layout on
// MediaTek firmware 4. Nickel has no signal for a disconnected device, so the
// observer listens to the service's own object signals. Every call is
// asynchronous.
class BluetoothObserver final : public QObject
{
    Q_OBJECT
public:
    BluetoothObserver(QObject *context, std::function<void(BluetoothStatus)> changed)
        : QObject(context), changed(std::move(changed)), serviceName(bluetoothServiceName())
    {
        // Qt5.2 does not initialize a default-constructed elapsed timer.
        lastHeartbeat.invalidate();
        const auto manager = reinterpret_cast<QObject *(*)()>(
                dlsym(RTLD_DEFAULT, "_ZN16BluetoothManager14sharedInstanceEv"));
        if (manager) {
            auto *object = manager();
            if (object && connect(object, SIGNAL(adapterPowered(bool)), this, SLOT(powered(bool))))
                adapter = object;
        }
        // An empty path matches every object of the service.
        bus.connect(serviceName, QString(), QStringLiteral("org.freedesktop.DBus.Properties"),
                    QStringLiteral("PropertiesChanged"), this,
                    SLOT(propertiesChanged(QDBusMessage)));
        bus.connect(serviceName, QString(), QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                    QStringLiteral("InterfacesAdded"), this, SLOT(interfacesAdded(QDBusMessage)));
        bus.connect(serviceName, QString(), QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                    QStringLiteral("InterfacesRemoved"), this,
                    SLOT(interfacesRemoved(QDBusMessage)));
        auto *service = new QDBusServiceWatcher(serviceName, bus,
                                                QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(service, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &, const QString &owner) {
                    devices.clear();
                    // A device query from the old owner must not refill the list.
                    ++deviceGeneration;
                    setPower(false, owner.isEmpty());
                    if (!owner.isEmpty())
                        query();
                });
        query();
    }

    // Discard any reply from before the wake or adapter change.
    void refresh()
    {
        setPower(false, false);
        query();
    }

    BluetoothPower power() const
    {
        if (!powerKnown || (!changed && (!adapter || !bus.isConnected())))
            return BluetoothPower::Unknown;
        return enabled ? BluetoothPower::On : BluetoothPower::Off;
    }

    void activity(QKeyEvent *event)
    {
        if (!enabled || !event || event->type() != QEvent::KeyPress)
            return;
        const int key = event->key();
        if (key != Qt::Key_Left && key != Qt::Key_Right && key != Qt::Key_Up && key != Qt::Key_Down)
            return;
        if (!event->nativeScanCode())
            return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto classify = reinterpret_cast<bool (*)(const void *, QKeyEvent *)>(
                dlsym(RTLD_DEFAULT, "_ZNK17AVRCPButtonFilter16isBluetoothEventEP9QKeyEvent"));
        // The supported native classifier reads only the event's scan code.
        if (!classify || !classify(nullptr, event))
            return;
#endif
        const auto eventType = reinterpret_cast<int (*)()>(
                dlsym(RTLD_DEFAULT, "_ZN23BluetoothHeartbeatEvent9eventTypeEv"));
        if (!eventType || !QCoreApplication::instance())
            return;
        const int type = eventType();
        if (type < QEvent::User || type > QEvent::MaxUser)
            return;
        if (lastHeartbeat.isValid() && lastHeartbeat.elapsed() < 5000)
            return;
        QCoreApplication::postEvent(QCoreApplication::instance(),
                                    new QEvent(static_cast<QEvent::Type>(type)));
        lastHeartbeat.start();
    }

private slots:

    void powered(bool value) { setPower(value, true); }

private:
    void setPower(bool value, bool known)
    {
        powerKnown = known;
        ++generation;
        if (!changed) {
            enabled = value;
            diagnostic("bluetooth-power", { { "power", int(power()) } }, false);
            return;
        }
        if (enabled == value)
            return;
        enabled = value;
        if (!enabled)
            lastHeartbeat.invalidate();
        // Devices that stayed connected while the adapter was off, or that
        // connected before this observer started, are listed again.
        if (enabled)
            queryDevices();
        report();
    }

private slots:

    void propertiesChanged(const QDBusMessage &message)
    {
        const auto arguments = message.arguments();
        if (arguments.size() < 2)
            return;
        if (message.path() == QStringLiteral("/org/bluez/hci0")
            && arguments.at(0).toString() == QStringLiteral("org.bluez.Adapter1")) {
            const auto key = QStringLiteral("Powered");
            const auto value = qdbus_cast<QVariantMap>(arguments.at(1)).value(key);
            if (value.userType() == QMetaType::Bool)
                powered(value.toBool());
            else if (value.isValid() || qdbus_cast<QStringList>(arguments.value(2)).contains(key))
                refresh();
            return;
        }
        if (!changed || arguments.at(0).toString() != deviceInterface())
            return;
        const auto properties = qdbus_cast<QVariantMap>(arguments.at(1));
        if (!properties.contains(QStringLiteral("Connected")))
            return;
        ++deviceGeneration;
        setConnected(message.path(), connectedProperty(properties));
    }

    void interfacesAdded(const QDBusMessage &message)
    {
        const auto arguments = message.arguments();
        if (arguments.size() < 2)
            return;
        const auto added = interfaces(dbusArgument(arguments.at(1)));
        if (qdbus_cast<QDBusObjectPath>(arguments.at(0)).path() == QStringLiteral("/org/bluez/hci0")
            && added.contains(QStringLiteral("org.bluez.Adapter1")))
            refresh();
        if (!changed || !added.contains(deviceInterface()))
            return;
        ++deviceGeneration;
        setConnected(qdbus_cast<QDBusObjectPath>(arguments.at(0)).path(),
                     connectedProperty(added.value(deviceInterface())));
    }

    void interfacesRemoved(const QDBusMessage &message)
    {
        const auto arguments = message.arguments();
        if (arguments.size() < 2)
            return;
        const auto removed = qdbus_cast<QStringList>(arguments.at(1));
        if (qdbus_cast<QDBusObjectPath>(arguments.at(0)).path() == QStringLiteral("/org/bluez/hci0")
            && removed.contains(QStringLiteral("org.bluez.Adapter1")))
            refresh();
        if (!changed || !removed.contains(deviceInterface()))
            return;
        ++deviceGeneration;
        setConnected(qdbus_cast<QDBusObjectPath>(arguments.at(0)).path(), false);
    }

private:
    void query()
    {
        const auto requestGeneration = generation;
        // QDBusInterface introspection and QObject::property both wait for
        // replies. Send the firmware's adapter query without either wrapper.
        auto request = QDBusMessage::createMethodCall(
                serviceName, QStringLiteral("/org/bluez/hci0"),
                QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
        request << QStringLiteral("org.bluez.Adapter1") << QStringLiteral("Powered");
        auto *pending = new QDBusPendingCallWatcher(bus.asyncCall(request, 1500), this);
        connect(pending, &QDBusPendingCallWatcher::finished, this,
                [this, requestGeneration](QDBusPendingCallWatcher *call) {
                    const QDBusPendingReply<QDBusVariant> reply = *call;
                    call->deleteLater();
                    // A live notification is newer than this initial snapshot.
                    if (requestGeneration != generation)
                        return;
                    const auto power = adapterPower(reply);
                    setPower(power == BluetoothPower::On, power != BluetoothPower::Unknown);
                });
    }

    // Lists the connected devices once. A missing service or method lists
    // none.
    void queryDevices()
    {
        const auto requestGeneration = deviceGeneration;
        auto request =
                QDBusMessage::createMethodCall(serviceName, QStringLiteral("/"),
                                               QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                                               QStringLiteral("GetManagedObjects"));
        auto *pending = new QDBusPendingCallWatcher(bus.asyncCall(request, 1500), this);
        connect(pending, &QDBusPendingCallWatcher::finished, this,
                [this, requestGeneration](QDBusPendingCallWatcher *call) {
                    const QDBusMessage reply = call->reply();
                    call->deleteLater();
                    // A device signal is newer than this snapshot.
                    if (requestGeneration != deviceGeneration
                        || reply.type() != QDBusMessage::ReplyMessage
                        || reply.arguments().isEmpty())
                        return;
                    devices = connectedDevices(dbusArgument(reply.arguments().at(0)));
                    report();
                });
    }

    void setConnected(const QString &path, bool connected)
    {
        if (connected)
            devices.insert(path);
        else
            devices.remove(path);
        report();
    }

    void report()
    {
        BluetoothStatus status;
        status.enabled = enabled;
        status.connected = enabled && !devices.isEmpty();
        if (reported && status.enabled == last.enabled && status.connected == last.connected)
            return;
        reported = true;
        last = status;
        if (diagnosticsActive())
            diagnostic("bluetooth-status",
                       { { "enabled", enabled }, { "connected", status.connected } }, false);
        changed(status);
    }

    std::function<void(BluetoothStatus)> changed;
    const QString serviceName;
    quint64 generation = 0, deviceGeneration = 0;
    QDBusConnection bus = QDBusConnection::systemBus();
    QPointer<QObject> adapter;
    bool enabled = false, reported = false, powerKnown = false;
    QSet<QString> devices;
    BluetoothStatus last;
    QElapsedTimer lastHeartbeat;
};
} // namespace

void refreshNativeBluetoothPower(QObject *context)
{
    if (auto *observer =
                context->findChild<BluetoothObserver *>(QString(), Qt::FindDirectChildrenOnly))
        observer->refresh();
    else
        new BluetoothObserver(context, {});
}

BluetoothPower observedBluetoothPower(QObject *context)
{
    if (context) {
        if (auto *observer = context->findChild<BluetoothObserver *>())
            return observer->power();
    }
    return BluetoothPower::Unknown;
}

void observeNativeBluetooth(QObject *context, std::function<void(BluetoothStatus)> changed)
{
    new BluetoothObserver(context, std::move(changed));
}

void queryNativeBluetoothPower(QObject *context, std::function<void(BluetoothPower)> answer)
{
    if (!QDBusConnection::systemBus().isConnected()) {
        answer(BluetoothPower::Unknown);
        return;
    }
    auto request = QDBusMessage::createMethodCall(
            bluetoothServiceName(), QStringLiteral("/org/bluez/hci0"),
            QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    request << QStringLiteral("org.bluez.Adapter1") << QStringLiteral("Powered");
    // The power saver at sleep waits for this answer, so keep the timeout short.
    auto *pending = new QDBusPendingCallWatcher(
            QDBusConnection::systemBus().asyncCall(request, 500), context);
    QObject::connect(pending, &QDBusPendingCallWatcher::finished, context,
                     [answer](QDBusPendingCallWatcher *call) {
                         const QDBusPendingReply<QDBusVariant> reply = *call;
                         call->deleteLater();
                         answer(adapterPower(reply));
                     });
}

void reportNativeBluetoothActivity(QObject *context, QKeyEvent *event)
{
    if (!context)
        return;
    if (auto *observer = context->findChild<BluetoothObserver *>())
        observer->activity(event);
}
} // namespace kobalt

#include "native_bluetooth.moc"
