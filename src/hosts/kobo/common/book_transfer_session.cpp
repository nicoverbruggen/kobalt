#include "book_transfer_session.h"
#include "app/library/transfer_dialog.h"
#include "book_transfer_power.h"
#include "native_network_state.h"
#include "native_ui.h"
#include "platform/api/reader_host_services.h"
#include "support/qt_compat.h"
#include "update_wifi.h"
#include <QTimer>
#include <utility>

namespace kobalt::nickel {
namespace {
// Keep Kobalt's own radio cleanup out of the way, in addition to observing
// Nickel's power policy. Both holds end as soon as the listener stops.
struct TransferWifi final : QObject
{
    UpdateWifiUse use;
};
} // namespace

BookTransferSession::BookTransferSession(library::TransferDialog *view, Scan scan,
                                         std::function<void()> refresh, QObject *parent)
    : QObject(parent), dialog(view), scan(std::move(scan)), refresh(std::move(refresh))
{
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this] { requestScan(); });
    server.changed = [this](const library::TransferStatus &state) { statusChanged(state); };
    const QPointer<BookTransferSession> guard(this);
    view->downloadsChanged = [guard](bool on) {
        if (guard)
            guard->server.allowDownloads(on);
    };
    view->done = [guard] {
        if (guard)
            guard->done();
    };
    view->hidden = [guard] {
        // Nickel can cover the page while importing. The listener is
        // already closed, so keep its completion unless the host takes
        // storage.
        if (guard && !guard->importOwner && guard->screen != Screen::Sleeping)
            guard->interrupt();
    };
    connect(view, &QObject::destroyed, this, [this] {
        dialog.clear();
        if (!importOwner && deferredImport == Import::None)
            interrupt();
    });
}

void BookTransferSession::start(const QString &address, const QString &directory,
                                library::TransferCatalog catalog)
{
    wifiOwner = std::make_unique<TransferWifi>();
    protectBookTransfer(wifiOwner.get());
    server.start(address, directory, QStringLiteral("/mnt/onboard"), std::move(catalog));
    observeNativeWifi(wifiOwner.get(), [this](WifiStatus state) {
        if (!state.enabled || !state.connected)
            disconnected();
    });
    // The address can change on DHCP renewal without a disconnect signal.
    auto *check = new QTimer(wifiOwner.get());
    connect(check, &QTimer::timeout, this, [this, address] {
        if (transferWifiAddress() != address)
            disconnected();
    });
    check->start(3000);
}

void BookTransferSession::disconnected()
{
    if (lost || screen != Screen::Open)
        return;
    lost = true;
    server.stop();
}

void BookTransferSession::statusChanged(const library::TransferStatus &state)
{
    if (!listening)
        return;
    if (state.stopped) {
        listening = false;
        wifiOwner.reset();
        received = state.received > 0;
        if (!dialog)
            return drain();
        if (finishing && screen == Screen::Open)
            return done();
        if (screen != Screen::Open && !received)
            return interrupt();
    }
    if (dialog && !finishing && (state.stopped || screen == Screen::Open))
        dialog->updateStatus(state, lost);
    if (state.stopped && screen == Screen::Waking)
        wake();
}

void BookTransferSession::done()
{
    if (importOwner || !dialog)
        return;
    if (listening) {
        finishing = true;
        server.stop();
        return;
    }
    finishing = false;
    if (!std::exchange(received, false))
        return interrupt();
    // A private shelf belongs to Kobalt alone.
    if (!scan)
        return imported(true);
    dialog->importing();
    importOwner = std::make_unique<QObject>();
    requestScan();
}

void BookTransferSession::requestScan()
{
    if (!importOwner)
        return;
    if (!attemptsLeft)
        return imported(false);
    if (!scan(importOwner.get(), [this] { imported(true); })) {
        --attemptsLeft;
        retry.start(1000);
        return;
    }
    // An accepted request must never be resubmitted, even if Nickel
    // omits doneProcessing. Use the remainder of the 30 second budget.
    qt::later(attemptsLeft * 1000, this, [this] {
        if (importOwner)
            imported(false);
    });
}

void BookTransferSession::sleep()
{
    // Hide before Nickel captures the page. A completed batch can still
    // be imported after unlock, but waking never starts another listener.
    if (!importOwner && deferredImport == Import::None && (!dialog || (!listening && !received)))
        return interrupt();
    if (retry.isActive()) {
        retry.stop();
        parked = true;
    }
    screen = Screen::Sleeping;
    if (dialog)
        dialog->hide();
    server.stop();
}

void BookTransferSession::wake()
{
    if (screen != Screen::Sleeping && screen != Screen::Waking)
        return;
    if (listening) {
        screen = Screen::Waking;
        return;
    }
    screen = Screen::Open;
    if (finishing)
        done();
    else if (std::exchange(parked, false))
        requestScan();
    if (deferredImport != Import::None) {
        const bool success = std::exchange(deferredImport, Import::None) == Import::Success;
        imported(success);
        if (success)
            return;
    }
    if (!dialog)
        return;
    dialog->show();
    dialog->raise();
    dialog->setFocus();
}

void BookTransferSession::imported(bool success)
{
    importOwner.reset();
    if (screen == Screen::Sleeping) {
        deferredImport = success ? Import::Success : Import::Failed;
        return;
    }
    if (refresh)
        refresh();
    if (!success && dialog)
        dialog->importFailed();
    else
        interrupt();
}

void BookTransferSession::interrupt(std::function<void()> drained)
{
    importOwner.reset();
    retry.stop();
    deferredImport = Import::None;
    if (dialog) {
        auto *view = dialog.data();
        dialog.clear();
        view->hidden = {};
        view->downloadsChanged = {};
        view->done = {};
        view->hide();
        view->deleteLater();
    }
    if (drained)
        waiting.push_back(std::move(drained));
    if (listening)
        server.stop();
    else
        drain();
}

void BookTransferSession::drain()
{
    deleteLater();
    const auto callbacks = std::exchange(waiting, {});
    for (const auto &ready : callbacks)
        ready();
}
} // namespace kobalt::nickel
