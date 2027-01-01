#pragma once
#include "ui/dialogs/modal_overlay.h"
#include <atomic>
#include <memory>

class QHBoxLayout;

namespace kobalt::library {
struct TransferStatus;

// The host owns the listener. Closing its screen must also end the session.
class TransferDialog final : public ui::ModalOverlay
{
public:
    TransferDialog(QWidget *parent, bool privateShelf);
    void updateStatus(const TransferStatus &state, bool wifiLost = false);
    void cancelTermination();
    void connecting();
    void connectionFailed();
    void importing();
    void importFailed();
    std::function<void()> done, hidden;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QImage modules;
    void fitConnection();
    void requestFinish();
    void finishSession();
    QWidget *confirmation = nullptr;
    QString receiving;
    std::shared_ptr<std::atomic_bool> uploadActive;
    QLabel *instructions, *scan, *qr, *noPin, *manual, *address, *shortcut, *code, *status,
            *alternative, *destination;
    const QString destinationText;
    QHBoxLayout *pin;
    QWidget *connection = nullptr, *divider, *details;
    bool stacked = false;
    ui::ActionButton *finish;
    void message(const QString &text, bool closing = false);
};
} // namespace kobalt::library
