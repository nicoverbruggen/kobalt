#include "debug_page.h"
#include "app/reader/settings/connections.h"
#include "app/reader/settings/settings_rows.h"
#include "platform/api/reader_host_services.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/radio_list.h"
#include <QPointer>
#include <QVBoxLayout>

namespace kobalt::reader {
using settingsRows::section;
using settingsRows::settingsOption;
using ui::listAction;

void DebugPage::build(QWidget *debugPage, bool radioSimulation)
{
    debugPage->setObjectName("settingsDebugOptions");
    auto *debugRows = new QVBoxLayout(debugPage);
    debugRows->setContentsMargins(0, 0, 0, 0);
    debugRows->setSpacing(0);
    section(debugPage, debugRows, "settingsDebugCacheHeading",
            strings::get("debug.section_caches"));
    evictBookCacheButton = listAction(
            debugPage, debugRows, "settingsDebugEvictCache", strings::get("debug.evict_cache"),
            [] { }, true);
    evictBookCacheButton->setDescription(strings::get("debug.evict_cache_description"));
    clearCachesButton = listAction(
            debugPage, debugRows, "settingsDebugClearCaches", strings::get("debug.clear_caches"),
            [] { }, true);
    clearCachesButton->setDescription(strings::get("debug.clear_caches_description"));
    section(debugPage, debugRows, "settingsDebugDiagnosticsHeading",
            strings::get("debug.section_diagnostics"));
    detailedDiagnosticsOption =
            settingsOption(debugPage, "settingsDebugDetailedDiagnostics",
                           strings::get("debug.detailed_diagnostics"),
                           strings::get("debug.detailed_diagnostics_description"));
    debugRows->addWidget(detailedDiagnosticsOption);
    clearDiagnosticLogButton = listAction(debugPage, debugRows, "settingsDebugClearLog",
                                          strings::get("debug.clear_log"), [] { });
    section(debugPage, debugRows, "settingsDebugDeviceHeading",
            strings::get("debug.section_device"));
    debugVersionButton = listAction(debugPage, debugRows, "settingsDebugVersion",
                                    strings::get("debug.version"), [] { });
    debugQtButton =
            listAction(debugPage, debugRows, "settingsDebugQt", strings::get("debug.qt"), [] { });
    debugFirmwareButton = listAction(debugPage, debugRows, "settingsDebugFirmware",
                                     strings::get("debug.firmware"), [] { });
    debugCoresButton = listAction(debugPage, debugRows, "settingsDebugCores",
                                  strings::get("debug.cores"), [] { });
    debugStorageButton = listAction(debugPage, debugRows, "settingsDebugStorage",
                                    strings::get("debug.storage"), [] { });
    // The facts open nothing: a tap reads them again.
    for (auto *fact : { debugVersionButton, debugQtButton, debugFirmwareButton, debugCoresButton,
                        debugStorageButton })
        fact->setChevron(false);
    // As Restore defaults: the action asks before it closes the book.
    evictBookCacheButton->setCaption(strings::get("settings.asks_first"));
    clearCachesButton->setCaption(strings::get("settings.asks_first"));
    if (radioSimulation) {
        section(debugPage, debugRows, "settingsDebugRadiosHeading",
                strings::get("debug.section_radios"));
        radioHostButton = listAction(debugPage, debugRows, "settingsDebugRadioHost",
                                     strings::get("debug.radio_host"), [] { });
        slowRadiosOption = settingsOption(debugPage, "settingsDebugSlowRadios",
                                          strings::get("debug.slow_radios"),
                                          strings::get("debug.slow_radios_description"));
        debugRows->addWidget(slowRadiosOption);
    }
    debugRows->addStretch(1);
}

namespace {
QString radioHostLabel(SimulatedRadios host)
{
    switch (host) {
    case SimulatedRadios::Kobo4:
        return strings::get("debug.radio_kobo4");
    case SimulatedRadios::Kobo4WithoutBluetooth:
        return strings::get("debug.radio_kobo4_no_bluetooth");
    case SimulatedRadios::Kobo6:
        return strings::get("debug.radio_kobo6");
    case SimulatedRadios::None:
        break;
    }
    return strings::get("debug.radio_none");
}
} // namespace

void DebugPage::populateRadioHosts(ui::RadioList *choices)
{
    const QVector<QPair<SimulatedRadios, const char *>> hosts{
        { SimulatedRadios::None, "debug.radio_none_description" },
        { SimulatedRadios::Kobo4, "debug.radio_kobo4_description" },
        { SimulatedRadios::Kobo4WithoutBluetooth, "debug.radio_kobo4_no_bluetooth_description" },
        { SimulatedRadios::Kobo6, "debug.radio_kobo6_description" },
    };
    if (choices->options().isEmpty())
        for (const auto &host : hosts)
            choices->add(QString("settingsDebugRadioHost%1").arg(int(host.first)),
                         radioHostLabel(host.first), strings::get(host.second));
}

void DebugPage::bind(const storage::Paths &paths, const ReaderDevelopment &development,
                     Connections &connections, std::function<void(bool)> askCacheEviction)
{
    detach();
    diagnostics = std::make_unique<DebugDiagnosticsController>(*this, paths);
    auto *owner = diagnostics.get();
    QObject::connect(evictBookCacheButton, &QPushButton::clicked, owner,
                     [askCacheEviction] { askCacheEviction(false); });
    QObject::connect(clearCachesButton, &QPushButton::clicked, owner,
                     [askCacheEviction] { askCacheEviction(true); });
    QObject::connect(detailedDiagnosticsOption, &QCheckBox::clicked, owner,
                     &DebugDiagnosticsController::setDetailed);
    QObject::connect(clearDiagnosticLogButton, &QPushButton::clicked, owner,
                     &DebugDiagnosticsController::clearLog);
    for (auto *fact : { debugVersionButton, debugQtButton, debugFirmwareButton, debugCoresButton,
                        debugStorageButton })
        QObject::connect(fact, &QPushButton::clicked, owner,
                         &DebugDiagnosticsController::refreshFacts);
    if (!radioHostButton)
        return;
    const auto showHost = [this](SimulatedRadios host) {
        radioHostButton->setCaption(radioHostLabel(host).toUpper());
    };
    showHost(development.simulatedRadios());
    QPointer<DebugDiagnosticsController> guard(owner);
    const auto chosen = [this, guard, &development, &connections, showHost](SimulatedRadios host) {
        if (!guard)
            return;
        development.simulateRadios(host);
        if (!guard)
            return;
        showHost(host);
        connections.refresh();
        if (guard)
            connectionsChanged(connections.available());
    };
    QObject::connect(radioHostButton, &QPushButton::clicked, owner, [this, &development, chosen] {
        showRadioHosts(development.simulatedRadios(), chosen);
    });
    slowRadiosOption->setChecked(development.slowRadioChanges());
    QObject::connect(slowRadiosOption, &QCheckBox::clicked, owner,
                     [&development](bool on) { development.setSlowRadioChanges(on); });
}

void DebugPage::detach()
{
    diagnostics.reset();
}

void DebugPage::show(bool debugMode)
{
    if (diagnostics)
        diagnostics->show(debugMode);
}

void DebugPage::showDiagnostics(bool enabled, bool switchable)
{
    detailedDiagnosticsOption->setChecked(enabled);
    detailedDiagnosticsOption->setEnabled(switchable);
    detailedDiagnosticsOption->setDescription(
            strings::get(switchable ? "debug.detailed_diagnostics_description"
                                    : "debug.detailed_diagnostics_fixed"));
}

void DebugPage::showDevice(const QString &version, const QString &cores)
{
    debugVersionButton->setCaption(version);
    debugQtButton->setCaption(QString::fromLatin1(qVersion()));
    debugCoresButton->setCaption(cores);
}

void DebugPage::showFacts(const QString &firmware, const QString &storage, const QString &log)
{
    debugFirmwareButton->setCaption(firmware);
    debugStorageButton->setCaption(storage);
    clearDiagnosticLogButton->setCaption(log);
}
} // namespace kobalt::reader
