#pragma once
#include "dialog_theme.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "hosts/shared/start_screen.h"
#include "support/strings.h"
#include "ui/dialogs/notice_modal.h"
#include <QCoreApplication>

namespace kobalt::readerota {
inline void showSuccess(QWidget *host, const QPalette &palette, bool reading)
{
    const auto message =
            strings::get("about.reader_update_success").arg(QCoreApplication::applicationVersion());
    auto *notice = new ui::NoticeModal(
            host, { message, strings::get("about.reader_update_success_title"), {} },
            { reading ? strings::get("library.continue_reading") : strings::get("common.continue"),
              "continueAfterUpdate" });
    applyDialogTheme(notice, palette);
    notice->dismissed = [notice] {
        notice->hide();
        notice->deleteLater();
    };
    QObject::connect(notice->primaryButton(), &QPushButton::clicked, notice, notice->dismissed);
    notice->show();
    notice->raise();
    notice->fitCard();
    notice->primaryButton()->setFocus();
}

// Register after the host's opened handler so the reader has replaced the loader.
// If the first opening fails or is cancelled, never show this on a later book.
inline void announceUpdate(QWidget *host, ReaderLifecycleController &controller,
                           shell::StartScreen *start, const QString &book)
{
    if (controller.problem() != storage::ProfileRecovery::Problem::None
        || !controller.recoveryNotice().message.isEmpty())
        return;
    if (book.isEmpty()) {
        if (start->isVisible() && start->libraryShown())
            showSuccess(host, start->palette(), false);
        return;
    }
    const auto opened = QObject::connect(
            &controller, &ReaderLifecycleController::opened, host,
            [host, &controller, book] {
                auto *reader = controller.window();
                if (host->isVisible() && controller.path() == book && reader && reader->isVisible())
                    showSuccess(host, reader->palette(), true);
            },
            Qt::SingleShotConnection);
    QObject::connect(
            &controller, &ReaderLifecycleController::closed, host,
            [opened] { QObject::disconnect(opened); }, Qt::SingleShotConnection);
}
} // namespace kobalt::readerota
