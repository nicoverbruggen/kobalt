#pragma once
#include "battery_tracker.h"
#include <QDir>
#include <QFile>

namespace kobalt::nickel {
// The kernel exposes both counters in microamp hours. Do not mix in design
// capacity, voltage or current, or guess which of several batteries to use.
class BatteryGauge
{
public:
    explicit BatteryGauge(const QByteArray &product = qgetenv("PRODUCT"),
                          const QString &root = QStringLiteral("/sys/class/power_supply"))
    {
        // Only these Kobo models use fractional drain. Other devices can
        // expose plausible but constant counters, so skip discovery there.
        if (product != "spaBW" && product != "spaKoboBW" && product != "spaColour"
            && product != "spaKoboColour" && product != "monza" && product != "monzaKobo")
            return;
        const QDir supplies(root);
        for (const auto &name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const auto path = supplies.filePath(name) + QLatin1Char('/');
            if (read(path + QStringLiteral("type")) != "Battery")
                continue;
            if (!directory.isEmpty()) {
                directory.clear();
                return;
            }
            directory = path;
        }
        if (!directory.isEmpty()
            && (!QFile::exists(directory + QStringLiteral("charge_now"))
                || !QFile::exists(directory + QStringLiteral("charge_full"))))
            directory.clear();
    }

    BatteryTracker::Charge sample() const
    {
        if (directory.isEmpty())
            return {};
        bool ok = false;
        const auto remaining = read(directory + QStringLiteral("charge_now")).toLongLong(&ok);
        if (!ok || remaining < 0)
            return {};
        const auto full = read(directory + QStringLiteral("charge_full")).toLongLong(&ok);
        if (!ok || full <= 0 || remaining > full)
            return {};
        return { remaining, full };
    }

private:
    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.read(64).trimmed() : QByteArray();
    }

    QString directory;
};
} // namespace kobalt::nickel
