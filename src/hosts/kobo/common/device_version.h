#pragma once
#include <QByteArray>
#include <QList>
#include <QRegularExpression>
#include <QString>

namespace kobalt::nickel {
enum class HardwareFamily { Unknown, Vintage, Legacy, Recent };

struct DeviceVersion
{
    QString firmware;
    QString hardwareUuid;
    HardwareFamily family = HardwareFamily::Unknown;
};

// Kobo assigns model IDs out of release order. Classify only the Kobo
// models in doc/device-support.md, even when other readers share their platform.
inline HardwareFamily hardwareFamilyForModel(quint64 model)
{
    switch (model) {
    case 390: // Libra Colour
    case 391: // Clara BW
    case 393: // Clara Colour
    case 395: // Clara BW (TPV)
        return HardwareFamily::Recent;

    // Models with at most 256 MiB of RAM.
    case 310: // Touch A/B
    case 320: // Touch C
    case 330: // Glo
    case 360: // Aura
    case 375: // Aura Edition 2 v1
    case 379: // Aura Edition 2 v2
    case 382: // Nia
        return HardwareFamily::Vintage;

    case 350: // Aura HD
    case 370: // Aura H2O
    case 371: // Glo HD
    case 372: // Touch 2.0
    case 373: // Aura ONE
    case 374: // Aura H2O Edition 2 v1
    case 376: // Clara HD
    case 377: // Forma
    case 378: // Aura H2O Edition 2 v2
    case 380: // Forma 32 GB
    case 381: // Aura ONE Limited Edition
    case 383: // Sage
    case 384: // Libra H2O
    case 386: // Clara 2E
    case 387: // Elipsa
    case 388: // Libra 2
    case 389: // Elipsa 2E
        return HardwareFamily::Legacy;
    default:
        return HardwareFamily::Unknown;
    }
}

// Keep only the firmware and model fields of .kobo/version. The first field
// contains a serial number and must never reach diagnostics.
inline DeviceVersion parseDeviceVersion(const QByteArray &version)
{
    const auto line = version.trimmed();
    if (line.contains('\0') || line.contains('\n') || line.contains('\r'))
        return {};
    const auto fields = line.split(',');
    if (fields.size() != 6)
        return {};

    DeviceVersion result;
    static const QRegularExpression firmwarePattern(QStringLiteral("^[0-9]+(?:\\.[0-9]+){2,}$"));
    const auto firmware = QString::fromLatin1(fields[2].trimmed());
    if (firmwarePattern.match(firmware).hasMatch())
        result.firmware = firmware;

    static const QRegularExpression hardwarePattern(
            QStringLiteral("^00000000-0000-0000-0000-([0-9]{12})$"));
    const auto hardware = QString::fromLatin1(fields[5].trimmed());
    const auto match = hardwarePattern.match(hardware);
    if (match.hasMatch()) {
        result.hardwareUuid = hardware;
        result.family = hardwareFamilyForModel(match.captured(1).toULongLong());
    }
    return result;
}
} // namespace kobalt::nickel
