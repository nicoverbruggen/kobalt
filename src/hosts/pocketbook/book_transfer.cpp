#include "book_transfer.h"
#include "app/library/transfer_dialog.h"
#include "support/diagnostics.h"
#include <QGuiApplication>
#include <inkview.h>
#include <utility>

namespace kobalt::pocketbook {
library::TransferDialog *BookTransfer::show(QWidget *parent, const QString &folder,
                                            library::TransferCatalog index)
{
    if (active())
        return nullptr;
    auto *view = new library::TransferDialog(parent, false);
    pending = std::move(index);
    dialog = view;
    const QPointer<BookTransfer> owner(this);
    view->downloadsChanged = [owner](bool on) {
        if (owner)
            owner->server.allowDownloads(on);
    };
    view->done = view->hidden = [this] { finish(); };
    connect(view, &QObject::destroyed, this, [this] {
        if (!dialog && running())
            finish();
    });
    view->show();
    view->raise();
    view->setFocus();
    address = transferWifiAddress();
    diagnostic("pocketbook-transfer-network",
               { { "has_address", !address.isEmpty() },
                 { "network_flags", QueryNetwork() },
                 { "network_state", int(GetNetState()) } });
    if (!address.isEmpty()) {
        startReceiver(folder);
    } else {
        connecting = true;
        view->connecting();
        // InkView can finish before DHCP assigns an IPv4 address or before
        // the connection picker returns focus to Kobalt.
        wifi = requestWifi([this, folder](bool ok) {
            wifi.reset();
            if (!ok) {
                finish();
                return;
            }
            waitForAddress(folder, 40);
        });
    }
    return view;
}

void BookTransfer::waitForAddress(const QString &folder, int retries)
{
    if (!dialog || !connecting)
        return;
    if (QGuiApplication::applicationState() == Qt::ApplicationActive)
        address = transferWifiAddress();
    if (!address.isEmpty()) {
        connecting = false;
        startReceiver(folder);
    } else if (retries > 0) {
        QTimer::singleShot(250, dialog.data(),
                           [this, folder, retries] { waitForAddress(folder, retries - 1); });
    } else {
        connecting = false;
        diagnostic(
                "pocketbook-transfer-no-address",
                { { "network_flags", QueryNetwork() },
                  { "network_state", int(GetNetState()) },
                  { "foreground", QGuiApplication::applicationState() == Qt::ApplicationActive } });
        dialog->connectionFailed();
        stopped(false);
    }
}

void BookTransfer::startReceiver(const QString &folder)
{
    server.changed = [this](const library::TransferStatus &state) { changed(state); };
    listening = true;
    lost = false;
    ticks = 0;
    keepConnected();
    connect(&watchdog, &QTimer::timeout, dialog.data(), [this] {
        if (!listening || lost)
            return;
        if (transferWifiAddress() != address) {
            lost = true;
            server.stop();
        } else if (++ticks == 10) {
            ticks = 0;
            keepConnected();
        }
    });
    watchdog.start(3000);
    server.start(address, folder, QStringLiteral("/mnt/ext1"), std::move(pending));
}

void BookTransfer::keepConnected()
{
    NetMgrPing();
    PostponeTimedPoweroff();
}

void BookTransfer::changed(const library::TransferStatus &state)
{
    if (state.stopped) {
        listening = false;
        watchdog.stop();
        received = state.received > 0;
        if (!dialog)
            return finish();
        // Keep the summary after a disconnect or idle timeout. No power
        // hold is needed while the user reads it.
        stopped(false);
    }
    if (dialog)
        dialog->updateStatus(state, lost);
}

void BookTransfer::finish()
{
    connecting = false;
    pending = {};
    wifi.reset();
    watchdog.stop();
    if (dialog) {
        auto *view = dialog.data();
        dialog.clear();
        view->downloadsChanged = {};
        view->hidden = {};
        view->done = {};
        view->hide();
        view->deleteLater();
    }
    if (listening)
        server.stop();
    else
        stopped(std::exchange(received, false));
}
} // namespace kobalt::pocketbook
