#include "ui/controls/buttons/button.h"
#include "segmented_row.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/qt_font.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "row_layout.h"

namespace kobalt::ui {
SegmentedRow::SegmentedRow(QWidget *parent, QVBoxLayout *rows, const char *name,
                           const QString &label, const QString &detail)
{
    frame = new QFrame(parent);
    frame->setObjectName(name);
    if (label.isEmpty()) {
        row = horizontalRow();
        rows->addLayout(row);
        row->setSpacing(0);
        row->addStretch(1);
        row->addWidget(frame, 6);
        row->addStretch(1);
    } else {
        row = labeledRow(parent, rows, label, detail, QString(name) + "Detail");
        row->addWidget(frame, 1);
    }
    layout = new QHBoxLayout(frame);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    group = new QButtonGroup(frame);
}

void SegmentedRow::prepend(QWidget *control)
{
    row->insertWidget(0, control);
}

void SegmentedRow::append(QWidget *control)
{
    row->addWidget(control);
}

QPushButton *SegmentedRow::add(const QString &name, const QString &text)
{
    auto *button = new Button(text, frame);
    button->setObjectName(name);
    button->setCheckable(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setProperty("segment_first", group->buttons().isEmpty());
    // QSS heights exclude padding. Every segment has the same 72px hit area.
    setLook(button, looks::segment(button->property("segment_first").toBool()));
    group->addButton(button);
    layout->addWidget(button, 1);
    return button;
}
} // namespace kobalt::ui
