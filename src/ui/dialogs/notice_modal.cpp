#include "notice_modal.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include "ui/controls/paging.h"

namespace kobalt::ui {
NoticeModal::NoticeModal(QWidget *parent, const ModalContent &content, const ModalAction &action)
    : ModalOverlay(parent)
{
    setDimmed(true);
    const auto heading = modalContent(card(), content);
    title = heading.title;
    description = heading.description;
    primary = makeModalButton(card(), action, true);
    card()->adaptiveActions({ primary });
    setStandardModal(true);
}
} // namespace kobalt::ui
