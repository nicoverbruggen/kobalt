#include "save_error_view.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/brand_icon.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QLocale>
#include <QTimer>
#include "ui/style/metrics.h"
#include "platform/api/display_refresh.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QPointer>
#include <QProgressBar>
#include <QPainter>
#include <QFontMetricsF>
#include <QScreen>
#include <functional>
#include "support/reading_density.h"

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

ui::ModalContent saveErrorContent(SaveErrorView::Cause cause, const QString &error, bool retried,
                                  bool savedLocally, ReaderBrand nativeBrand)
{
    using Cause = SaveErrorView::Cause;
    ui::ModalContent content;
    switch (cause) {
    case Cause::Settings:
        content.title = strings::get("reader.settings_write_error");
        content.description = strings::get("reader.settings_write_error_description");
        break;
    case Cause::TimedOut:
        content.title = strings::get("closing.timeout");
        content.description = strings::get("closing.timeout_detail");
        break;
    case Cause::Failed:
        content.title = strings::get("closing.failed");
        content.description = strings::get("closing.failed_detail");
        break;
    }
    if (!error.isEmpty())
        content.description += "\n\n" + error;
    if (retried)
        content.description += "\n\n" + strings::get("closing.quit_warning");
    else if (savedLocally)
        content.description += "\n\n" + closeNowDetail(nativeBrand);
    return content;
}
} // namespace

SaveErrorView::SaveErrorView(QWidget *parent, const QString &error, bool retried, Cause cause,
                             bool savedLocally, ReaderBrand nativeBrand)
    : ui::ChoiceModal(parent, saveErrorContent(cause, error, retried, savedLocally, nativeBrand),
                      { strings::get("closing.return"), "closeSaveReturn" },
                      { strings::get("closing.retry"), "closeSaveRetry" })
{
    setObjectName("closeSaveError");
    if (retried || savedLocally) {
        quit = ui::makeModalButton(
                card(),
                { strings::get(retried ? "closing.quit" : "closing.close_now"), "closeSaveQuit" },
                false);
        quit->ensurePolished();
        quit->setFixedHeight(ui::metrics::chrome::actionHeight);
        card()->rows()->addWidget(quit);
    }
}
} // namespace kobalt
