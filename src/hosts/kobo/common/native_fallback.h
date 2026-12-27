#pragma once
#include <QObject>
#include <QString>
#include <functional>
class QDialog;

namespace kobalt {
namespace nickel {
bool canReturnToBook();
void reportStartupFailure(bool storage = false);
void reportDeferredStartup(const QString &reason);
void cancelStartupFailure();
} // namespace nickel

// Nickel owns the modal styling and OK button; no bundled assets are needed.
QDialog *showMissingAssetsAlert(const QString &installedVersion, bool filesystemRecovery = false);

// Keep a single error pending until Nickel can display it without covering
// another dialog, a locked screen or a USB transfer.
class NativeErrorAlert final : public QObject
{
public:
    using QObject::QObject;
    void request(const QString &message, std::function<void()> dismissed = {});
    void cancel();

private:
    bool eventFilter(QObject *, QEvent *event) override;
    void queueCheck();
    QString pending;
    std::function<void()> onDismissed;
    bool queued = false;
    bool shown = false;
};

// Close the opening view before invoking Nickel, so its dialogs stay visible.
void bindReaderFallback(QObject *owner, QDialog *dialog, std::function<void()> openStock,
                        int automaticDelay = -1);
} // namespace kobalt
