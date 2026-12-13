#include "modal_content.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include "ui/controls/paging.h"

namespace kobalt::ui {
PopupCard::Heading modalContent(PopupCard *card, const ModalContent &content)
{
    Q_ASSERT(!content.title.trimmed().isEmpty());
    if (!content.image.isNull())
        card->image(content.image);
    return card->heading(content.title, content.description,
                         content.titleName.isEmpty() ? QStringLiteral("modalTitle")
                                                     : content.titleName,
                         "modalDescription");
}
} // namespace kobalt::ui
