#pragma once
#include "device_version.h"
#include "platform/posix/diagnostics.h"
#include "support/diagnostics.h"
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>

namespace kobalt::nickel {
// A repair may have left files on the user partition long before this boot.
// Check only their names, even when detailed logging is off.
inline void checkOnboardRecoveryFiles(const QString &root)
{
    diagnosticTask([root] {
        const QRegularExpression recovery(
                QStringLiteral("^(?:FSCK[0-9]{4}\\.(?:REC|[0-9]{3})|FILE[0-9]{4}\\.CHK)\\z"),
                QRegularExpression::CaseInsensitiveOption);
        QDirIterator entries(root, QStringList() << "FSCK*" << "FILE*",
                             QDir::Files | QDir::Hidden | QDir::NoSymLinks);
        int count = 0;
        while (entries.hasNext()) {
            entries.next();
            if (recovery.match(entries.fileName()).hasMatch())
                ++count;
        }
        if (count)
            diagnostic("fat-recovery-files", { { "count", count } }, DiagnosticSeverity::Warning);
    });
}

inline QString hardwareFamilyName(HardwareFamily family)
{
    switch (family) {
    case HardwareFamily::Recent:
        return QStringLiteral("recent");
    case HardwareFamily::Legacy:
        return QStringLiteral("legacy");
    case HardwareFamily::Vintage:
        return QStringLiteral("vintage");
    default:
        return QStringLiteral("unknown");
    }
}

inline QJsonObject diagnosticDeviceFields(const QByteArray &version)
{
    const auto device = parseDeviceVersion(version);
    QJsonObject result;
    if (!device.firmware.isEmpty())
        result["firmware"] = device.firmware;
    if (!device.hardwareUuid.isEmpty()) {
        result["hardware_uuid"] = device.hardwareUuid;
        result["hardware_family"] = hardwareFamilyName(device.family);
    }
    return result;
}

inline DiagnosticSystem diagnosticSystem()
{
    auto system = platform::processDiagnosticSystem([](const QString &path) {
        const QLatin1String nickel("/mnt/onboard/.kobo/");
        if (path.startsWith("/mnt/onboard/.adds/")
            || (path.startsWith(nickel) && !path.mid(nickel.size()).contains('/')))
            return path;
        return platform::diagnosticDescriptorName(path);
    });
    system.startup = [] {
        QFile version("/mnt/onboard/.kobo/version");
        return version.open(QIODevice::ReadOnly) ? diagnosticDeviceFields(version.read(512))
                                                 : QJsonObject();
    };
    return system;
}
} // namespace kobalt::nickel
