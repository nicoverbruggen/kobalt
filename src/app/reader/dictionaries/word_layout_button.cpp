#include "ui/controls/buttons/cell_button.h"
#include "word_layout_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "reading/reading_progress.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <climits>

namespace kobalt {
namespace chrome = ui::metrics::chrome;

WordLayoutButton::WordLayoutButton(QWidget *parent, const char *name)
    : ui::CellButton(ui::ControlIcon::Rows, parent)
{
    setObjectName(QLatin1String(name));
    setFocusPolicy(Qt::TabFocus);
    setRule(ui::Edges(Qt::LeftEdge) | Qt::BottomEdge);
    ui::setLook(this, ui::Look().minimumHeight(0));
    setMinimumHeight(0);
    setLargeWords(true);
}

void WordLayoutButton::setLargeWords(bool enabled)
{
    setGlyph(enabled ? ui::ControlIcon::Rows : ui::ControlIcon::Grid);
    const auto label = strings::get(enabled ? "words.show_list" : "words.show_grid");
    setAccessibleName(label);
    setToolTip(label);
}
} // namespace kobalt
