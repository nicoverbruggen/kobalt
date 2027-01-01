#include "hosts/kobo/common/book_transfer_power.h"
#include "hosts/kobo/common/native_symbol.h"
#include <QEvent>
#include <QTimer>

namespace kobalt::nickel {
void protectBookTransfer(QObject *owner)
{
    // 4.46.23852 WirelessWatchdog::filter observes NetworkReplyUpdated.
    // PowerManager::filter records TimeEvent as timeLastUsed for the sleep
    // alarm. Both paths inspect only the type. Address the filters directly
    // so the events cannot reach any other consumer or simulate user input.
    using Instance = QObject *(*)();
    using Filter = bool (*)(QObject *, QObject *, QEvent *);
    const auto radio = symbol<Instance>("_ZN16WirelessWatchdog14sharedInstanceEv");
    const auto network = symbol<Filter>("_ZN16WirelessWatchdog6filterEP7QObjectP6QEvent");
    const auto power = symbol<Instance>("_ZN12PowerManager14sharedInstanceEv");
    const auto activity = symbol<Filter>("_ZN12PowerManager6filterEP7QObjectP6QEvent");
    const auto eventType = symbol<int (*)()>("_ZN9TimeEvent9eventTypeEv");
    if ((!radio || !network) && (!power || !activity || !eventType))
        return;

    const auto renew = [=] {
        if (radio && network) {
            QEvent event(QEvent::NetworkReplyUpdated);
            if (auto *watchdog = radio())
                network(watchdog, owner, &event);
        }
        if (power && activity && eventType) {
            const int type = eventType();
            if (type >= QEvent::User && type <= QEvent::MaxUser) {
                QEvent event(static_cast<QEvent::Type>(type));
                if (auto *manager = power())
                    activity(manager, owner, &event);
            }
        }
    };
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, renew);
    timer->start(30000);
    renew();
}
} // namespace kobalt::nickel
