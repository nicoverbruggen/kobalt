#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/popup_window.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPopupCard(QApplication &app)
{
    for (int ppi : { 167, 212, 300 }) {
        kobalt::ui::setDensity(ppi);
        QWidget host;
        kobalt::ui::styleRoot(&host);
        kobalt::ui::PopupCard card(&host);
        auto *title = card.title("Use this font for new books?", "popupTitle");
        auto *message = card.message("Your current book keeps its own appearance settings.",
                                     "popupMessage");
        auto *actions = card.actions();
        auto *cancel = kobalt::ui::makeButton(&card, actions, "popupCancel", "Cancel", [] { });
        auto *confirm =
                kobalt::ui::makeButton(&card, actions, "popupConfirm", "Make default", [] { });
        card.fitToWidth(kobalt::ui::metrics::notice::cardWidth);
        card.show();
        host.show();
        app.processEvents();
        const int textPixels = kobalt::ui::metrics::chrome::labelText;
        require(title->font().pixelSize() == textPixels && title->font().bold(),
                "Popup title lost its shared typography");
        require(message->font().pixelSize() == textPixels && !message->font().bold(),
                "Popup body lost its shared typography");
        require(cancel->font().pixelSize() == textPixels
                        && confirm->font().pixelSize() == textPixels,
                "Popup actions inherited a different text size");
        require(cancel->height() == confirm->height(), "Popup actions have different heights");
        require(confirm->x() - cancel->geometry().right() - 1
                        == int(kobalt::ui::metrics::notice::cardGap),
                "Popup actions lost their shared gap");
        require(card.rect().contains(title->geometry()) && card.rect().contains(message->geometry())
                        && card.rect().contains(cancel->geometry())
                        && card.rect().contains(confirm->geometry()),
                "Popup content exceeds the card at this density");
        require(message->height() >= message->heightForWidth(message->width()),
                "Popup body clips wrapped text");
        host.hide();
    }
    kobalt::ui::setDensity(kobalt::ui::designPpi);
}
