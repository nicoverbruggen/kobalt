#pragma once
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/panel.h"
#include <QTimer>

namespace kobalt::ui {
class DescribedOption;
}

namespace kobalt {
class LightControls;

// A parked panel has no controller or book callbacks.
class LightPanel : public ui::Panel
{
public:
    LightPanel(LightControls &light, QWidget *parent);
    ~LightPanel() override;
    void bind(LightControls &controller);
    void detach();
    bool open();
    void setEdgeGesturesEnabled(bool brightness, bool warmth);
    void setDarkModeShortcut(bool visible, bool checked, bool enabled);
    std::function<void(bool)> darkModeChanged;
    std::function<void()> changed;
    std::function<QRect(int)> placement;
    std::function<int()> availableHeight;

protected:
    void hideEvent(QHideEvent *event) override;

private:
    LightControls *light = nullptr;
    ui::SettingSlider *brightnessSlider, *warmthSlider;
    QLabel *brightnessValue, *warmthValue, *swipeTip;
    QWidget *warmthRow, *swipeRow, *automaticRows;
    ui::DescribedOption *automaticBrightness, *automaticWarmth, *darkMode;
    QTimer poll;
    bool updating = false, warmthAutomatic = false, edgeGesturesEnabled = true;
    int warmthOriginal = -1;
    void finishWarmth(bool save);
    void refreshValues();
    void layoutPanel();
};
} // namespace kobalt
