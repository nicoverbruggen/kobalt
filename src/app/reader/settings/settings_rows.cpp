#include "settings_rows.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/rows/list_header.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QButtonGroup>
#include <QVariant>

namespace kobalt::reader::settingsRows {
namespace chrome = ui::metrics::chrome;

ui::DescribedOption *settingsOption(QWidget *parent, const QString &name, const QString &label,
                                    const QString &description, bool first, bool leading)
{
    auto *option = new ui::DescribedOption(label, description, parent);
    option->setObjectName(name);
    auto presentation = option->presentation();
    presentation.indicator = ui::DescribedOption::Indicator::Square;
    presentation.pressedFill = true;
    presentation.leadingIndicator = leading;
    presentation.dividers = Qt::BottomEdge;
    if (first)
        presentation.dividers |= Qt::TopEdge;
    presentation.horizontalInset = chrome::inset;
    presentation.labelPixels = chrome::labelText;
    presentation.descriptionPixels = chrome::descriptionText;
    presentation.indicatorSize = { chrome::checkSize, chrome::checkSize };
    presentation.minimumRowHeight = chrome::optionHeight;
    option->setPresentation(presentation);
    return option;
}

ui::ListHeader *section(QWidget *parent, QBoxLayout *rows, const char *name, const QString &caption)
{
    auto *header = new ui::ListHeader(parent);
    header->setObjectName(name);
    header->setShaded(true);
    header->setCaptions(caption.toUpper());
    header->setFixedHeight(header->sizeHint().height());
    rows->addWidget(header);
    return header;
}

QPushButton *segmentButton(QWidget *parent, QHBoxLayout *layout, QButtonGroup *group,
                           const QString &name, const QString &text)
{
    auto *button = new ui::Button(text, parent);
    button->setObjectName(name);
    button->setCheckable(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setProperty("segment_first", group->buttons().isEmpty());
    ui::setLook(button, ui::looks::segment(button->property("segment_first").toBool()));
    group->addButton(button);
    layout->addWidget(button, 1);
    return button;
}
} // namespace kobalt::reader::settingsRows
