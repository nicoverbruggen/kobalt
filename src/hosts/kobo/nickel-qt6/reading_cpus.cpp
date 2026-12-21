#include "hosts/kobo/common/reading_cpus.h"
#include "hosts/kobo/common/native_symbol.h"
#include <QCoreApplication>
#include <QEvent>
#include <QString>
#include <new>

namespace kobalt::nickel {
int ReadingCpus::requestedCores()
{
    // Firmware 6 requests three even on a dual-core reader.
    return 3;
}

bool ReadingCpus::post(int cores)
{
    auto *application = QCoreApplication::instance();
    if (!application || QCoreApplication::closingDown())
        return false;
    using Construct = void (*)(void *, const QString &, int, int, bool);
    const auto construct =
            symbol<Construct>("_ZN18CPUAllocationEventC1ERK7QStringi15CPUFreqGovernorb");
    if (!construct)
        return false;

    // ReadingController::setVolume allocates 0x24 bytes on firmware 6 ARM.
    // Use our own context so a release cannot remove Nickel's request.
    // Keep Nickel's reader arguments for the governor and CPU idle flag.
    auto *event = static_cast<QEvent *>(::operator new(0x24));
    construct(event, QStringLiteral("KobaltReader"), cores, 3, false);
    QCoreApplication::postEvent(application, event);
    return true;
}
} // namespace kobalt::nickel
