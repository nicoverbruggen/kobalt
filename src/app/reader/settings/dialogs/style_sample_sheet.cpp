#include "style_sample_sheet.h"
#include "support/strings.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QHBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

int StyleSampleSheet::sheetWidth(const QWidget *parent)
{
    return qMax(1,
                qMin(int(ui::px(1264)), parent->width() - 2 * int(metrics::notice::sideClearance)));
}

void StyleSampleSheet::openCard(const QString &prefix, const QString &name)
{
    setObjectName(prefix + "Popup");
    setDimmed(true);
    setGeometry(parentWidget()->rect());
    auto *card = this->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::control::border,
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);

    // The sheet stays open while choosing. Close is the only way out besides
    // tapping outside, so it sits where Settings keeps its own close button.
    auto *header = new ui::Panel(card, Qt::BottomEdge);
    header->setFixedHeight(chrome::actionHeight);
    auto *headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(0);
    auto *title = new ui::InterfaceLabel(name, header);
    title->setObjectName("settingsAdvancedTextTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::font(chrome::labelText, true));
    headerRow->addWidget(title, 1);
    auto *close = new ui::CellButton(ui::ControlIcon::Close, header);
    close->setObjectName(prefix + "Close");
    close->setAccessibleName(strings::get("settings.close"));
    close->setRule(Qt::LeftEdge);
    close->setFixedWidth(chrome::cellWidth);
    headerRow->addWidget(close);
    connect(close, &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    rows->addWidget(header);
}
} // namespace kobalt::reader
