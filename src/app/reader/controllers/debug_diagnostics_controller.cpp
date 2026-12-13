#include "debug_diagnostics_controller.h"
#include "app/reader/settings/pages/debug_page.h"
#include "build_info.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSysInfo>
#include <sys/statvfs.h>
#include <unistd.h>

namespace kobalt::reader {

namespace {
QString bytesText(qint64 value)
{
    if (value < 0)
        return strings::get("debug.unknown");
    const bool gb = value >= 1000000000;
    const double amount = value / (gb ? 1000000000.0 : 1000000.0);
    return QString::number(amount, 'f', amount < 10 ? 1 : 0) + (gb ? " GB" : " MB");
}

// The bytes of the regular files below `directory`. Reads storage.
qint64 folderBytes(const QString &directory)
{
    qint64 total = 0;
    QDirIterator files(directory, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        files.next();
        total += files.fileInfo().size();
    }
    return total;
}

struct DebugFacts
{
    QString firmware;
    qint64 freeBytes = -1, cacheBytes = -1, logBytes = -1;
};
} // namespace

DebugDiagnosticsController::DebugDiagnosticsController(DebugPage &view, const storage::Paths &paths)
    : page(view), profile(paths.directory), caches{ paths.documentCache(), paths.previews() }
{
}

void DebugDiagnosticsController::setDetailed(bool on)
{
    if (diagnosticsMarker().isEmpty())
        return;
    setDetailedDiagnostics(on);
    diagnostic("detailed-diagnostics", { { "enabled", on } }, DiagnosticSeverity::Warning);
    refreshFacts();
}

void DebugDiagnosticsController::clearLog()
{
    clearDiagnosticLog();
    refreshFacts();
}

void DebugDiagnosticsController::show(bool debugMode)
{
    const bool switchable = !diagnosticsMarker().isEmpty();
    page.showDiagnostics(detailedDiagnostics(), switchable);
    const auto release = QStringLiteral(KOBALT_VERSION);
    auto version = release.mid(release.startsWith('v') ? 1 : 0);
    if (kobaltCommit[0] != '\0')
        version += QStringLiteral(" · ") + QString::fromLatin1(kobaltCommit)
                + (KOBALT_COMMIT_MODIFIED ? "*" : "");
    const long online = sysconf(_SC_NPROCESSORS_ONLN), configured = sysconf(_SC_NPROCESSORS_CONF);
    page.showDevice(
            version.toUpper(),
            online > 0 && configured > 0
                    ? strings::get("debug.cores_value").arg(online).arg(configured).toUpper()
                    : strings::get("debug.unknown").toUpper());
    if (debugMode)
        refreshFacts();
}

void DebugDiagnosticsController::refreshFacts()
{
    // The firmware, the free space and the sizes read storage: the logging
    // worker reads them and the panel shows them when they arrive.
    QPointer<DebugDiagnosticsController> guard(this);
    const bool queued = diagnosticTask([guard, profile = profile, caches = caches] {
        DebugFacts facts;
        facts.firmware = diagnosticStartupFields().value("firmware").toString();
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
        // Desktop hosts have no firmware. Reads the system's release file.
        if (facts.firmware.isEmpty())
            facts.firmware = QSysInfo::prettyProductName();
#endif
        struct statvfs storage{};
        if (statvfs(QFile::encodeName(profile).constData(), &storage) == 0)
            facts.freeBytes = qint64(storage.f_bavail) * qint64(storage.f_frsize);
        facts.cacheBytes = 0;
        for (const auto &cache : caches)
            facts.cacheBytes += folderBytes(cache);
        facts.logBytes = diagnosticLogBytes();
        kobalt::qt::invoke(
                qApp,
                [guard, facts] {
                    if (!guard)
                        return;
                    const auto &firmware = facts.firmware;
                    guard->page.showFacts(
                            (firmware.isEmpty() ? strings::get("debug.unknown") : firmware)
                                    .toUpper(),
                            strings::get("debug.storage_value")
                                    .arg(bytesText(facts.freeBytes), bytesText(facts.cacheBytes))
                                    .toUpper(),
                            bytesText(facts.logBytes).toUpper());
                },
                Qt::QueuedConnection);
    });
    if (!queued) {
        const auto unknown = strings::get("debug.unknown").toUpper();
        page.showFacts(unknown, unknown, unknown);
    }
}

} // namespace kobalt::reader
