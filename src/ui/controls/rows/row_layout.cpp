#include "row_layout.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/qt_font.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "control_row.h"

namespace kobalt::ui {
QHBoxLayout *horizontalRow()
{
    auto *line = new QHBoxLayout;
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(metrics::control::itemGap);
    return line;
}

QHBoxLayout *labeledRow(QWidget *parent, QVBoxLayout *rows, const QString &label,
                        const QString &detail, const QString &detailName)
{
    auto *row = new ControlRow(parent);
    rows->addWidget(row);
    auto *labels = new QVBoxLayout(row->caption());
    labels->setContentsMargins(0, 0, metrics::control::captionRight, 0);
    labels->setSpacing(px(2));
    auto *caption = new ui::InterfaceLabel(label, row->caption());
    caption->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    caption->setWordWrap(true);
    setTreeLook(caption, looks::font(metrics::text::secondary));
    labels->addWidget(caption);
    if (!detail.isEmpty()) {
        auto *value = new InterfaceLabel(detail, row->caption());
        value->setObjectName(detailName);
        value->setWordWrap(true);
        setTreeLook(value, looks::font(metrics::control::captionValueText).inked(Tone::Note));
        labels->addWidget(value);
    }
    return row->controls();
}
} // namespace kobalt::ui
