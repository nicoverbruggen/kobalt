#include "reader_p.h"
#include "app/reader/settings/settings_panel.h"
#include "settings/preferences.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <utility>

namespace kobalt::reader {
void Reader::buildKosync()
{
    KosyncController::Callbacks callbacks;
    callbacks.lifecycle = [this] {
        return KosyncController::Lifecycle{ lifecycleHidden, closing(), savingExit(),
                                            exitPending() };
    };
    callbacks.suspended = [this] { return homePositionPending || services.lifecycle.suspended(); };
    callbacks.ereaderPreview = [this] {
        return services.display.devicePreview && services.display.devicePreview()
                && !services.display.phoneLayout;
    };
    callbacks.menuVisible = [this] { return topControls->isVisible(); };
    callbacks.settingsVisible = [this] { return settingsVisible(); };
    callbacks.choiceBlocked = [this] {
        return closeSaveError || positionPromptOpen() || annotation->mode() || searchPanel.shown()
                || dictionaryPanel.shown() || imageViewer.shown() || linksActive()
                || dictionaryWords->lookupPending() || appearanceEdit->panelOpen();
    };
    callbacks.progressBlocked = [this] { return progressBlocked(); };
    callbacks.publisherPagesEnabled = [this] { return publisherPagesEnabled(); };
    callbacks.fitSettings = [this] { fitSettings(); };
    callbacks.updateToolbar = [this] { updateKosyncToolbar(); };
    callbacks.showZenSettings = [this] { showZenSettings(); };
    callbacks.refresh = [this] { refresh(); };
    callbacks.flashAfterDismissal = [this] { requestFlash("kosync-dismiss"); };
    callbacks.savePosition = [this] {
        hostLifecycle->queueCheckpoint(BookLifecycleController::Report::Snapshot);
    };
    progressSync->initialize(*page, services.integrations, services.hardware.brand,
                             services.hardware.deviceName, services.lifecycle.monotonicMilliseconds,
                             std::move(callbacks));
    progressSync->bindAnnotations(*highlights, *bookmarks);
}

void Reader::showZenSettings()
{
    if (!general || !general->pageIsBuilt(SettingsPage::Zen))
        return;
    general->setZenLightAvailable(services.hardware.lightAvailable()
                                  && !general->controlsPage.draft().edgeLight);
    progressSync->showZenSync(*general);
}

void Reader::updateKosyncToolbar()
{
    if (!toolbarComposition.sync)
        return;
    toolbarComposition.sync->setVisible(progressSync->manualAvailable() && !zenMode());
    toolbarComposition.sync->setEnabled(!progressSync->busy());
}

bool Reader::wifiPowerSaverVisible() const
{
    return bool(services.hardware.turnOffWifi);
}

bool Reader::wifiPowerSaverApplies(bool sleeping) const
{
    if (!services.hardware.turnOffWifi || manualWifi
        || !preferences.value(appearance::wifiPowerSaverKey)
                    .toBool(appearance::wifiPowerSaverDefault)
        || !menuBluetooth || menuBluetooth->active())
        return false;
    // Nickel's own sync carries store books and books from services that
    // sync through it, and uploads their position when the book closes.
    if (book->usesNativeCloudSync())
        return false;
    // Automatic KOSync expects a connection while the book is open. At sleep
    // its last sync has ended, and wake connects again if it syncs.
    return sleeping || !progressSync->automaticAccount();
}

void Reader::scheduleWifiPowerSaving()
{
    // Reserve the connection before the daily check records today's date.
    if (!takesInput() || !wifiPowerSaverApplies() || !automaticUpdateDueDate().isEmpty())
        return;
    // Nickel runs part of shutdown on the UI thread. Give the first tap
    // priority, using the same quiet interval as the firmware 4 idle check.
    auto *timer = new QTimer(bookContext.get());
    timer->setObjectName("openingWifiTimer");
    openingWifiTimer = timer;
    timer->setSingleShot(true);
    timer->setTimerType(Qt::PreciseTimer);
    connect(timer, &QTimer::timeout, bookContext.get(), [this, timer] {
        openingWifiTimer.clear();
        timer->deleteLater();
        if (!takesInput() || session->busy() || book->deviceTransition() || !wifiPowerSaverApplies()
            || !automaticUpdateDueDate().isEmpty())
            return;
        services.hardware.turnOffWifi(
                bookContext.get(), WifiPowerMoment::Opening, [](bool turnedOff) {
                    diagnostic("wifi-power-saver",
                               qt::object({ { "turned_off", turnedOff }, { "moment", "open" } }));
                });
    });
    timer->start(1000);
}

// Nickel turns Wi-Fi off itself about 20 seconds after the sleep screen. With
// the power saver on, Kobalt does it as soon as the sleep sync has ended.
void Reader::saveWifiPowerAtSleep()
{
    cancelWifiPowerAtSleep();
    if (!lifecycleHidden || closing() || !wifiPowerSaverApplies(true))
        return;
    auto *request = new QObject(this);
    wifiSleepRequest = request;
    services.hardware.turnOffWifi(
            request, WifiPowerMoment::Sleep,
            [request = QPointer<QObject>(request)](bool turnedOff) {
                diagnostic("wifi-power-saver",
                           qt::object({ { "turned_off", turnedOff }, { "moment", "sleep" } }));
                if (request)
                    request->deleteLater();
            });
}

void Reader::cancelWifiPowerAtSleep()
{
    delete wifiSleepRequest.data();
}

} // namespace kobalt::reader
