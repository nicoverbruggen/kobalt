#include "hosts/kobo/common/reading_cpus.h"
#include "hosts/kobo/common/native_symbol.h"
#include <QCoreApplication>
#include <QEvent>
#include <QString>
#include <new>

namespace kobalt::nickel {
bool ReadingCpus::post(int cores)
{
    auto *application = QCoreApplication::instance();
    if (!application || QCoreApplication::closingDown())
        return false;
    using Construct = void (*)(void *, const QString &, int);
    const auto construct = symbol<Construct>("_ZN18CPUAllocationEventC1ERK7QStringi");
    if (!construct)
        return false;

    // ReadingController::setVolume allocates 0x14 bytes on firmware 4 ARM.
    // Use our own context so a release cannot remove Nickel's request.
    auto *event = static_cast<QEvent *>(::operator new(0x14));
    construct(event, QStringLiteral("KobaltReader"), cores);
    QCoreApplication::postEvent(application, event);
    return true;
}
} // namespace kobalt::nickel
