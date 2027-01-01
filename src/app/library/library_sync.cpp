#include "library_sync.h"
#include "app/reader/settings/settings_panel.h"
#include "platform/api/reader_host_services.h"
#include "support/strings.h"

namespace kobalt::library {
using Coordinator = kosync::SyncCoordinator;

LibrarySync::LibrarySync(const QString &path, const ReaderHostServices &host,
                         reader::SettingsPanel &settings, reader::KosyncPage &account)
    : panel(settings),
      page(account),
      http(host.integrations.kosyncHttp ? host.integrations.kosyncHttp() : nullptr),
      client(path, nullptr, http.get()),
      coordinator(
              client, host.integrations.syncNetwork, {},
              [this](const Coordinator::Event &event) {
                  if (event.kind == Coordinator::EventKind::Status
                      || event.kind == Coordinator::EventKind::Completed)
                      status(event.message);
              },
              false)
{
    const auto model = host.hardware.deviceName;
    client.setDefaultDeviceName(model.isEmpty() ? QStringLiteral("Kobalt")
                                                : model + QStringLiteral(" (Kobalt)"));
    const bool preview = host.display.devicePreview && host.display.devicePreview();
    page.setBookAvailable(false);
    page.setScheduleFeatures(host.integrations.kosyncSleepWake || preview,
                             host.integrations.kosyncWifiControl || preview);
    page.tabOpened = [this] { detect(); };
    panel.kosyncSchedule.modeChanged = [this](kosync::Mode mode) { saved(client.setMode(mode)); };
    panel.kosyncSchedule.scheduleChanged = [this](const kosync::Schedule &schedule) {
        saved(client.setSchedule(schedule));
    };
    page.loginRequested = [this] { login(); };
    page.logoutRequested = [this] {
        coordinator.cancel();
        if (!client.logout())
            return status(strings::get("kosync.storage_error"));
        page.clearPassword();
        refresh();
        status(strings::get("kosync.signed_out"));
    };
    page.revertRequested = [this] {
        page.clearPassword();
        refresh();
        status({});
    };
    page.serverTypeChanged = [this](kosync::ServerType type) {
        if (type == client.serverType() || coordinator.busy())
            return;
        if (!client.setServerType(type))
            return status(strings::get("kosync.storage_error"));
        page.setServerType(type, false);
        page.setServerSystem(client.serverSystemLabel());
        page.setSendMetadata(client.sendMetadata());
        page.setAnnotations(client.canSyncAnnotations(), client.syncAnnotations());
        status({});
        detect();
    };
    page.filenameMatchingChanged = [this](bool on) {
        const bool ok = client.setFilenameMatching(on);
        page.setLastSync(client.lastSync());
        page.setFilenameMatching(client.filenameMatching());
        status(strings::get(ok ? "kosync.matching_changed" : "kosync.storage_error"));
    };
    page.sendMetadataChanged = [this](bool on) {
        if (!client.setSendMetadata(on))
            status(strings::get("kosync.storage_error"));
        page.setSendMetadata(client.sendMetadata());
    };
    page.deviceNameChanged = [this](const QString &name) {
        const bool ok = client.setDeviceName(name);
        page.setDeviceName(client.customDeviceName(), client.defaultDeviceName());
        status(strings::get(ok ? "kosync.device_name_saved" : "kosync.storage_error"));
    };
    page.annotationsChanged = [this](bool on) {
        if (client.setupPending())
            saved(client.setSetupAnnotations(on));
        else if (on)
            confirmAnnotations();
        else
            saved(client.setSyncAnnotations(false));
    };
    page.startRequested = [this](bool annotations) {
        if (!client.setupPending() || coordinator.busy())
            return;
        if (annotations)
            confirmAnnotations();
        else
            saved(client.finishSetup(false));
    };
    refresh();
    page.setStatus(client.storageError(), false);
}

LibrarySync::~LibrarySync()
{
    page.detach();
    panel.kosyncSchedule.modeChanged = {};
    panel.kosyncSchedule.scheduleChanged = {};
}

void LibrarySync::prepareForSleep()
{
    page.dismissEditor();
    page.clearPassword();
}

void LibrarySync::refresh()
{
    page.setAnnotations(client.canSyncAnnotations(),
                        client.setupAnnotations() || client.syncAnnotations());
    page.setFilenameMatching(client.filenameMatching());
    page.setSendMetadata(client.sendMetadata());
    page.setDeviceName(client.customDeviceName(), client.defaultDeviceName());
    page.setServerType(client.serverType(), client.basicAuth());
    page.setAccount(client.server(), client.username(), client.signedIn(), client.mode(),
                    client.serverSystemLabel(), client.setupPending(), client.headers());
    page.setSchedule(client.schedule());
    page.setLastSync(client.lastSync());
}

void LibrarySync::status(const QString &message)
{
    page.setStatus(message, coordinator.busy());
    panel.fitContent(panel.size());
}

void LibrarySync::saved(bool ok)
{
    refresh();
    status(ok ? QString() : strings::get("kosync.storage_error"));
}

void LibrarySync::confirmAnnotations()
{
    if (!client.canSyncAnnotations())
        return;
    if (page.confirmAnnotations([this] {
            saved(client.setupPending() ? client.finishSetup(true)
                                        : client.setSyncAnnotations(true));
        }))
        client.annotationOfferShown();
}

void LibrarySync::detect()
{
    if (!client.signedIn() || client.canSyncAnnotations() || !coordinator.connected())
        return;
    client.detectSavedServer(
            [this](const QString &system) {
                if (page.server() != client.server())
                    return;
                page.setServerSystem(system);
                page.setSendMetadata(client.sendMetadata());
                page.setAnnotations(client.canSyncAnnotations(),
                                    client.setupAnnotations() || client.syncAnnotations());
                panel.fitContent(panel.size());
            },
            {});
}

void LibrarySync::login()
{
    if (coordinator.busy())
        return;
    const auto error =
            kosync::loginError(page.server(), page.username(), page.password(), page.headers());
    if (!error.isEmpty())
        return status(error);
    coordinator.login(
            page.server(), page.username(), page.password(),
            [this](const QString &error) {
                if (error.isEmpty()) {
                    page.clearPassword();
                    refresh();
                }
                status(error.isEmpty() ? strings::get("kosync.signed_in") : error);
            },
            [this](const QString &system) { page.setServerSystem(system); }, page.serverType(),
            page.headers());
}
} // namespace kobalt::library
