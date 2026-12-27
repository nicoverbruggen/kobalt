#include "native_fallback.h"
#include "diagnostics.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QApplication>
#include <QThread>
#include <QDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <dlfcn.h>
#include <memory>
#include <utility>

namespace kobalt {
namespace {
QPointer<NativeErrorAlert> startupAlert;

QDialog *showError(const QString &message)
{
    if (!qApp || QThread::currentThread() != qApp->thread())
        return nullptr;
    using ShowError = QDialog *(*)(const QString &, const QString &);
    static const auto show = reinterpret_cast<ShowError>(
            dlsym(RTLD_DEFAULT, "_ZN25ConfirmationDialogFactory15showErrorDialogERK7QStringS2_"));
    return show ? show(strings::get("native_ui.missing_assets_title"), message) : nullptr;
}

QWidget *availableWindow()
{
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return nullptr;
    for (auto *window : QApplication::topLevelWidgets()) {
        if (!window->isVisible() || !qobject_cast<QMainWindow *>(window))
            continue;
        // Nickel uses child widgets for these screens, even for its modal dialogs.
        for (auto *child : window->findChildren<QWidget *>()) {
            if (child->isVisible()
                && (qobject_cast<QDialog *>(child) || child->inherits("PinCodeInputDialog")
                    || child->inherits("AbstractPowerView")
                    || child->inherits("DragonQuiltedView")))
                return nullptr;
        }
        return window;
    }
    return nullptr;
}
} // namespace

bool nickel::canReturnToBook()
{
    auto *window = availableWindow();
    if (!window)
        return false;
    for (auto *child : window->findChildren<QWidget *>())
        if (child->isVisible()
            && (child->inherits("HomePageView") || child->inherits("GridLibraryView")
                || child->inherits("ListLibraryView") || child->inherits("DragonLibraryView")))
            return true;
    return false;
}

void nickel::reportStartupFailure(bool storage)
{
    if (!qApp)
        return;
    if (!startupAlert)
        startupAlert = new NativeErrorAlert(qApp);
    startupAlert->request(strings::get(storage ? "native_ui.startup_storage_message"
                                               : "native_ui.startup_message"));
}

void nickel::reportDeferredStartup(const QString &reason)
{
    // Rotation or a later book opening can resolve a screen wait.
    if (reason == "lifecycle")
        reportStartupFailure();
    else if (reason == "preferences" || reason == "startup-guard")
        reportStartupFailure(true);
}

void nickel::cancelStartupFailure()
{
    if (startupAlert)
        startupAlert->cancel();
}

// NickelHook calls this only after pinning the module and rolling back any
// installed hooks. The normal reader initialization may never run.
extern "C" void nh_initialization_failed(const char *hook, bool storage)
{
    if (!qApp)
        return;
    qt::invoke(
            qApp,
            [hook, storage] {
                setDiagnosticSystem(nickel::diagnosticSystem());
                initializeDiagnostics(QStringLiteral(KOBALT_CONFIG_DIR "/diagnostics"), false);
                QJsonObject fields;
                if (hook)
                    fields["hook"] = QString::fromLatin1(hook);
                diagnostic(storage ? "startup-failsafe-failed" : "startup-hooks-failed", fields,
                           DiagnosticSeverity::Error);
                nickel::reportStartupFailure(storage);
            },
            Qt::QueuedConnection);
}

QDialog *showMissingAssetsAlert(const QString &installedVersion, bool filesystemRecovery)
{
    return showError(strings::get(filesystemRecovery ? "native_ui.recovered_assets_message"
                                                     : "native_ui.missing_assets_message")
                             .arg(installedVersion));
}

void NativeErrorAlert::request(const QString &message, std::function<void()> dismissed)
{
    if (shown || !pending.isEmpty())
        return;
    pending = message;
    onDismissed = std::move(dismissed);
    qApp->installEventFilter(this);
    queueCheck();
}

void NativeErrorAlert::cancel()
{
    pending.clear();
    onDismissed = {};
    qApp->removeEventFilter(this);
}

bool NativeErrorAlert::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
        queueCheck();
    return false;
}

void NativeErrorAlert::queueCheck()
{
    if (queued)
        return;
    queued = true;
    qt::invoke(
            this,
            [this] {
                queued = false;
                if (pending.isEmpty() || QApplication::closingDown())
                    return;
                auto *window = availableWindow();
                if (!window)
                    return;
                shown = true;
                const QString message = pending;
                const auto dismissed = std::move(onDismissed);
                cancel();
                if (auto *dialog = showError(message)) {
                    if (dismissed)
                        connect(dialog, &QDialog::finished, this, dismissed);
                    diagnostic("startup-alert", { { "native", true } });
                    return;
                }
                // The firmware may also be missing the native dialog factory.
                auto *box = new QMessageBox(QMessageBox::Warning,
                                            strings::get("native_ui.missing_assets_title"), message,
                                            QMessageBox::Ok, window);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->setWindowModality(Qt::ApplicationModal);
                if (dismissed)
                    connect(box, &QDialog::finished, this, dismissed);
                box->show();
                diagnostic("startup-alert", { { "native", false } });
            },
            Qt::QueuedConnection);
}

void bindReaderFallback(QObject *owner, QDialog *dialog, std::function<void()> openStock,
                        int automaticDelay)
{
    // Qt 5.2 copies the functor when invoking it. Keep the consumed state shared
    // so acceptance runs once and cancellation releases the retained request.
    const auto pending = std::make_shared<std::function<void()>>(std::move(openStock));
    QObject::connect(dialog, &QDialog::finished, owner, [pending](int result) {
        auto action = std::exchange(*pending, {});
        if (result == QDialog::Accepted && action)
            action();
    });
    QObject::connect(owner, &QObject::destroyed, dialog, &QDialog::reject);
    if (automaticDelay >= 0)
        qt::later(automaticDelay, dialog, [dialog, pending] {
            if (*pending && dialog->isVisible())
                dialog->accept();
        });
}
} // namespace kobalt
