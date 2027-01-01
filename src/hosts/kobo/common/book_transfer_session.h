#pragma once
#include "library/transfer_server.h"
#include <QPointer>
#include <QTimer>
#include <functional>
#include <memory>
#include <vector>

namespace kobalt::library {
class TransferDialog;
}

namespace kobalt::nickel {
// A single dialog and its listener. The session outlives either host screen
// during a USB handoff so the worker can finish releasing its files.
class BookTransferSession final : public QObject
{
public:
    using Scan = std::function<bool(QObject *, std::function<void()>)>;
    BookTransferSession(library::TransferDialog *dialog, Scan scan, std::function<void()> refresh,
                        QObject *parent);
    void start(const QString &address, const QString &directory, library::TransferCatalog catalog);
    void sleep();
    void wake();
    void interrupt(std::function<void()> drained = {});

    bool holdsStandby() const { return listening || (importOwner && screen != Screen::Sleeping); }

    void statusChanged(const library::TransferStatus &state);

private:
    void done();
    void requestScan();
    enum class Import { None, Success, Failed };
    Import deferredImport = Import::None;
    void imported(bool success);
    void drain();
    void disconnected();

    QPointer<library::TransferDialog> dialog;
    library::TransferServer server;
    Scan scan;
    std::function<void()> refresh;
    std::unique_ptr<QObject> wifiOwner, importOwner;
    std::vector<std::function<void()>> waiting;
    QTimer retry;
    int attemptsLeft = 30;
    bool finishing = false, parked = false;
    enum class Screen { Open, Sleeping, Waking };
    Screen screen = Screen::Open;
    bool listening = true, lost = false, received = false;
};
} // namespace kobalt::nickel
