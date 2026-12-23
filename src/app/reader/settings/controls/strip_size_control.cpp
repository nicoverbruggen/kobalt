#include "settings/header_footer_layout.h"
#include "strip_size_control.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "font_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "model/appearance.h"
#include "support/reading_density.h"
#include "ui/style/look.h"

#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QRegion>
#include <QScrollBar>

namespace kobalt::reader {
namespace metrics = ui::metrics;
using ui::buttonIcon;
using ui::ControlIcon;

namespace {
QStringList stripMarkerLabels()
{
    return { strings::get("common.off"), strings::get("common.size_small_short"),
             strings::get("common.size_medium_short"), strings::get("common.size_large_short"),
             strings::get("common.size_extra_large_short") };
}
} // namespace

StripSizeControl::StripSizeControl(QWidget *parent, const QString &name, const QString &title,
                                   const QVector<int> &markers, ui::SettingSlider::MarkerMode mode)
    : ui::ControlRow(parent)
{
    auto *line = controls();
    auto *caption = this->caption();
    auto *captionRows = new QVBoxLayout(caption);
    captionRows->setContentsMargins(0, 0, metrics::control::captionRight, 0);
    captionRows->setSpacing(0);
    setMarkerBand(metrics::control::sliderLabelHeight);
    auto *labels = new QVBoxLayout;
    labels->setSpacing(ui::px(2));
    auto *heading = new QHBoxLayout;
    heading->setContentsMargins(0, 0, 0, 0);
    heading->setSpacing(ui::px(6));
    auto *titleLabel = new ui::InterfaceLabel(title, caption);
    ui::setTreeLook(titleLabel, ui::looks::font(metrics::text::secondary));
    heading->addWidget(titleLabel, 1);
    labels->addLayout(heading);
    valueLabel = new ui::InterfaceLabel(caption);
    valueLabel->setObjectName(name + "Value");
    ui::setTreeLook(valueLabel,
                    ui::looks::font(metrics::control::captionValueText).inked(ui::Tone::Note));
    labels->addWidget(valueLabel);
    captionRows->addLayout(labels);
    captionRows->setAlignment(labels, Qt::AlignVCenter);
    // Above the controls, the size sits beside the title, as slider values do,
    // so the caption takes one line.
    stackedChanged = [captionRows, labels, heading, value = valueLabel](bool stacked) {
        auto margins = captionRows->contentsMargins();
        margins.setRight(stacked ? 0 : int(metrics::control::captionRight));
        captionRows->setContentsMargins(margins);
        if (stacked) {
            labels->removeWidget(value);
            heading->addWidget(value, 0, Qt::AlignRight | Qt::AlignVCenter);
        } else {
            heading->removeWidget(value);
            labels->addWidget(value);
        }
    };
    stackedChanged(property("caption_stacked").toBool());
    auto *less = new ui::StepButton(ControlIcon::Minus, this);
    auto *more = new ui::StepButton(ControlIcon::Plus, this);
    less->setObjectName(name + "Less");
    more->setObjectName(name + "More");
    less->setAccessibleName(strings::get("controls.decrease").arg(title.toLower()));
    more->setAccessibleName(strings::get("controls.increase").arg(title.toLower()));
    slider = new ui::SettingSlider(this, markers.first(), markers.last());
    slider->setObjectName(name);
    slider->setAccessibleName(title);
    slider->setMarkers(markers, mode);
    slider->setMarkerLabels(stripMarkerLabels());
    const auto step = [line](QWidget *button) {
        auto *column = new QVBoxLayout;
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        column->addSpacing(metrics::control::sliderLabelHeight);
        column->addWidget(button, 0, Qt::AlignVCenter);
        line->addLayout(column);
    };
    step(less);
    line->addWidget(slider, 1);
    step(more);
    connect(less, &QPushButton::clicked, slider, [this] { slider->nudge(-1); });
    connect(more, &QPushButton::clicked, slider, [this] { slider->nudge(1); });
    connect(slider, &QSlider::valueChanged, this, [this](int value) { showValue(value); });
    setSize(markers.first(), true);
}

void StripSizeControl::showValue(int value)
{
    QString text = strings::get("common.off");
    if (slider->minimum() != headerfooter::offSize || value != headerfooter::offSize)
        text = strings::get("reader.strip_size_value").arg(value);
    valueLabel->setText(text);
    slider->setAccessibleDescription(text);
}

void StripSizeControl::setSize(int pixels, bool shown)
{
    if (slider->interacting())
        return;
    slider->setValue(shown ? pixels : headerfooter::offSize);
    showValue(slider->value());
}
} // namespace kobalt::reader
