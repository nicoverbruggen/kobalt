#include "reader_p.h"
#include "platform/api/display_refresh.h"
#include "app/reader/settings/settings_panel.h"
#include "build_info.h"
#include "reading/rendering_mode.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/strings.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <sys/statvfs.h>
#include <unistd.h>

namespace kobalt::reader {
using kobalt::platform::textRefresh;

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

void Reader::buildDebugSettings()
{
    auto *settings = general;
    connect(settings->evictBookCacheButton, &QPushButton::clicked, this,
            [this] { askCacheEviction(false); });
    connect(settings->clearCachesButton, &QPushButton::clicked, this,
            [this] { askCacheEviction(true); });
    connect(settings->detailedDiagnosticsOption, &QCheckBox::clicked, this, [this](bool on) {
        if (diagnosticsMarker().isEmpty())
            return;
        setDetailedDiagnostics(on);
        diagnostic("detailed-diagnostics", { { "enabled", on } }, DiagnosticSeverity::Warning);
        refreshDebugFacts();
    });
    connect(settings->clearDiagnosticLogButton, &QPushButton::clicked, this, [this] {
        clearDiagnosticLog();
        refreshDebugFacts();
    });
    for (auto *fact :
         { settings->debugVersionButton, settings->debugQtButton, settings->debugFirmwareButton,
           settings->debugCoresButton, settings->debugStorageButton })
        connect(fact, &QPushButton::clicked, this, [this] { refreshDebugFacts(); });
    if (!settings->radioHostButton)
        return;
    const auto &development = services.development;
    const auto showHost = [settings](SimulatedRadios host) {
        settings->radioHostButton->setCaption(kobalt::reader::radioHostLabel(host).toUpper());
    };
    showHost(development.simulatedRadios());
    connect(settings->radioHostButton, &QPushButton::clicked, this, [this, settings, showHost] {
        settings->showRadioHosts(services.development.simulatedRadios(),
                                 [this, settings, showHost](SimulatedRadios host) {
                                     services.development.simulateRadios(host);
                                     showHost(host);
                                     radioConnections().refresh();
                                     settings->setConnectionsShown(radioConnections().available());
                                 });
    });
    settings->slowRadiosOption->setChecked(development.slowRadioChanges());
    connect(settings->slowRadiosOption, &QCheckBox::clicked, this,
            [this](bool on) { services.development.setSlowRadioChanges(on); });
}

void Reader::showDebugSettings()
{
    auto *settings = general;
    const bool switchable = !diagnosticsMarker().isEmpty();
    settings->detailedDiagnosticsOption->setChecked(detailedDiagnostics());
    settings->detailedDiagnosticsOption->setEnabled(switchable);
    settings->detailedDiagnosticsOption->setDescription(
            strings::get(switchable ? "debug.detailed_diagnostics_description"
                                    : "debug.detailed_diagnostics_fixed"));
    const auto release = QStringLiteral(KOBALT_VERSION);
    auto version = release.mid(release.startsWith('v') ? 1 : 0);
    if (kobaltCommit[0] != '\0')
        version += QStringLiteral(" · ") + QString::fromLatin1(kobaltCommit)
                + (KOBALT_COMMIT_MODIFIED ? "*" : "");
    settings->debugVersionButton->setCaption(version.toUpper());
    settings->debugQtButton->setCaption(QString::fromLatin1(qVersion()));
    const long online = sysconf(_SC_NPROCESSORS_ONLN), configured = sysconf(_SC_NPROCESSORS_CONF);
    settings->debugCoresButton->setCaption(
            online > 0 && configured > 0
                    ? strings::get("debug.cores_value").arg(online).arg(configured).toUpper()
                    : strings::get("debug.unknown").toUpper());
    if (debugModeOption.checked())
        refreshDebugFacts();
}

void Reader::refreshDebugFacts()
{
    // The firmware, the free space and the sizes read storage: the logging
    // worker reads them and the panel shows them when they arrive.
    const auto profile = book->paths().directory;
    const auto caches = QStringList{ book->paths().documentCache(), book->paths().previews() };
    QPointer<Reader> guard(this);
    const bool queued = diagnosticTask([guard, profile, caches] {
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
                    if (!guard || !guard->general)
                        return;
                    auto *settings = static_cast<SettingsPanel *>(guard->general);
                    const auto &firmware = facts.firmware;
                    settings->debugFirmwareButton->setCaption(
                            (firmware.isEmpty() ? strings::get("debug.unknown") : firmware)
                                    .toUpper());
                    settings->debugStorageButton->setCaption(
                            strings::get("debug.storage_value")
                                    .arg(bytesText(facts.freeBytes), bytesText(facts.cacheBytes))
                                    .toUpper());
                    settings->clearDiagnosticLogButton->setCaption(
                            bytesText(facts.logBytes).toUpper());
                },
                Qt::QueuedConnection);
    });
    if (!queued) {
        auto *settings = general;
        settings->debugFirmwareButton->setCaption(strings::get("debug.unknown").toUpper());
        settings->debugStorageButton->setCaption(strings::get("debug.unknown").toUpper());
        settings->clearDiagnosticLogButton->setCaption(strings::get("debug.unknown").toUpper());
    }
}

void Reader::askCacheEviction(bool allBooks)
{
    if (evictionDialog || closing || exitPending)
        return;
    auto *choice = new ui::ChoiceModal(
            this,
            { strings::get(allBooks ? "debug.clear_caches_confirm_description"
                                    : "debug.evict_cache_confirm_description"),
              strings::get(allBooks ? "debug.clear_caches_title" : "debug.evict_cache_title"),
              {},
              "cacheEvictionPrompt" },
            { strings::get("common.cancel"), "cacheEvictionCancel" },
            { strings::get(allBooks ? "debug.clear" : "debug.evict"), "cacheEvictionConfirm" });
    evictionDialog = choice;
    evictionDialog->setObjectName("cacheEviction");
    auto finish = [this, allBooks](bool evict) {
        if (!evictionDialog)
            return;
        evictionDialog->hide();
        evictionDialog->deleteLater();
        evictionDialog.clear();
        if (!evict) {
            refresh();
            return;
        }
        // The close saves the place in the book as usual. Instead of keeping
        // the book for a quick return, closeEvent() evicts its cache.
        cacheEviction = allBooks ? 2 : 1;
        diagnostic("document-cache-eviction-requested", { { "all_books", allBooks } },
                   DiagnosticSeverity::Warning);
        close();
    };
    choice->dismissed = [finish] { finish(false); };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [finish] { finish(true); });
    for (auto *widget : evictionDialog->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(evictionDialog);
    evictionDialog->show();
    evictionDialog->raise();
    evictionDialog->setFocus();
}
} // namespace kobalt::reader
