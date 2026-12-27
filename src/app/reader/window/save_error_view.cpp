#include "save_error_view.h"
#include "support/strings.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/metrics.h"

namespace kobalt {
SaveErrorView::SaveErrorView(QWidget *parent)
    : ui::ChoiceModal(parent,
                      { strings::get("sleep.reading_time_failed_detail"),
                        strings::get("sleep.reading_time_failed"),
                        {} },
                      { strings::get("closing.return"), "sleepSaveReturn" },
                      { strings::get("sleep.retry_save"), "sleepSaveRetry" })
{
    setObjectName("sleepSaveError");
}

namespace {
QString closeNowDetail(ReaderBrand brand)
{
    switch (brand) {
    case ReaderBrand::Kobo:
        return strings::get("closing.close_now_detail_kobo");
    case ReaderBrand::Tolino:
        return strings::get("closing.close_now_detail_tolino");
    default:
        return strings::get("closing.close_now_detail");
    }
}

ui::ModalContent saveErrorContent(const QString &error, SaveErrorOptions options,
                                  ReaderBrand nativeBrand)
{
    using Cause = SaveErrorOptions::Cause;
    ui::ModalContent content;
    switch (options.cause) {
    case Cause::Settings:
        content.title = strings::get("reader.settings_write_error");
        content.description = strings::get("reader.settings_write_error_description");
        break;
    case Cause::TimedOut:
        content.title = strings::get("closing.timeout");
        content.description = strings::get("closing.timeout_detail");
        break;
    case Cause::RetryFailed:
        content.title = strings::get("closing.retry_failed");
        content.description = strings::get("closing.quit_warning");
        break;
    case Cause::Failed:
        content.title = strings::get("closing.failed");
        content.description = strings::get("closing.failed_detail");
        break;
    }
    if (!error.isEmpty())
        content.description += "\n\n" + error;
    if (options.quit == SaveErrorOptions::Quit::Discard && options.cause != Cause::RetryFailed)
        content.description += "\n\n" + strings::get("closing.quit_warning");
    else if (options.quit == SaveErrorOptions::Quit::CloseNow)
        content.description += "\n\n" + closeNowDetail(nativeBrand);
    return content;
}
} // namespace

SaveErrorView::SaveErrorView(QWidget *parent, const QString &error, SaveErrorOptions options,
                             ReaderBrand nativeBrand)
    : ui::ChoiceModal(parent, saveErrorContent(error, options, nativeBrand),
                      { strings::get("closing.return"), "closeSaveReturn" },
                      { strings::get("closing.retry"), "closeSaveRetry" })
{
    setObjectName("closeSaveError");
    if (options.quit != SaveErrorOptions::Quit::Unavailable) {
        const bool discard = options.quit == SaveErrorOptions::Quit::Discard;
        quit = ui::makeModalButton(
                card(),
                { strings::get(discard ? "closing.quit" : "closing.close_now"), "closeSaveQuit" },
                false);
        quit->ensurePolished();
        quit->setFixedHeight(ui::metrics::chrome::actionHeight);
        card()->rows()->addWidget(quit);
    }
}
} // namespace kobalt
