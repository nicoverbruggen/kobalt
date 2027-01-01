#include "hosts/kobo/common/book_transfer_power.h"
#include "hosts/kobo/common/native_symbol.h"
#include <QTimer>

namespace kobalt::nickel {
void protectBookTransfer(QObject *owner)
{
    // These are the same clock updates used by the firmware 6 event filters.
    // Leave either policy to Nickel if its interface is unavailable.
    using Instance = QObject *(*)();
    using Update = void (*)(QObject *);
    const auto radio = symbol<Instance>("_ZN12WifiWatchdog14sharedInstanceEv");
    const auto network = symbol<Update>("_ZN12WifiWatchdog23updateLastActivityToNowEv");
    const auto power = symbol<Instance>("_ZN12PowerManager14sharedInstanceEv");
    const auto activity = symbol<Update>("_ZN12PowerManager14updateLastUsedEv");
    if ((!radio || !network) && (!power || !activity))
        return;

    const auto renew = [=] {
        if (radio && network) {
            if (auto *watchdog = radio())
                network(watchdog);
        }
        if (power && activity) {
            if (auto *manager = power())
                activity(manager);
        }
    };
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, renew);
    timer->start(30000);
    renew();
}
} // namespace kobalt::nickel
