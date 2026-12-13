#include "library_action_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "library/library_index.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QPainter>
#include <QVBoxLayout>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;

ui::Button *libraryActionButton(QWidget *parent, const QString &text, const char *name,
                                bool primary)
{
    auto *button = new ui::ActionButton(text, parent);
    button->setObjectName(name);
    button->setPrimaryAction(primary);
    ui::setLook(button,
                (primary ? ui::looks::primary() : ui::looks::outlined()).size(chrome::labelText));
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    button->setFocusPolicy(Qt::StrongFocus);
    return button;
}
} // namespace kobalt::library
