#pragma once
#include "ui/controls/buttons/dropdown_button.h"
#include "font_button.h"
#include "ui/controls/panel.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/paging.h"
#include <QStackedWidget>
#include <QVBoxLayout>

namespace kobalt::ui {
class InterfaceLabel;
}

namespace kobalt::reader {
class StripSizeControl final : public ui::ControlRow
{
public:
    StripSizeControl(QWidget *parent, const QString &name, const QString &title,
                     const QVector<int> &markers, ui::SettingSlider::MarkerMode mode);
    void setSize(int pixels, bool shown);
    ui::SettingSlider *slider;

private:
    void showValue(int value);
    QLabel *valueLabel;
};
} // namespace kobalt::reader
