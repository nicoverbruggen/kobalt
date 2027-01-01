#pragma once

#include "library/transfer_server.h"
#include "network.h"
#include <QPointer>
#include <QTimer>

class QWidget;

namespace kobalt::library {
class TransferDialog;
}

namespace kobalt::pocketbook {
class BookTransfer final : public QObject
{
public:
    library::TransferDialog *show(QWidget *parent, const QString &folder,
                                  library::TransferCatalog index);
    void finish(library::TransferServer::StopReason reason =
                        library::TransferServer::StopReason::Interrupted);

    bool active() const { return listening || !dialog.isNull(); }

    bool running() const { return listening || connecting; }

    bool prompting() const { return bool(wifi); }

    std::function<void(bool)> stopped;

private:
    void waitForAddress(const QString &folder, int retries);
    void startReceiver(const QString &folder);
    void keepConnected();
    void changed(const library::TransferStatus &state);

    WifiRequest wifi;
    bool connecting = false;
    library::TransferServer server;
    library::TransferCatalog pending;
    QPointer<library::TransferDialog> dialog;
    QTimer watchdog;
    QString address;
    int ticks = 0;
    bool listening = false, lost = false, received = false;
};
} // namespace kobalt::pocketbook
