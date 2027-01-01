#pragma once
#include "appearance_preview.h"
#include <functional>
#include "ui/controls/buttons/dropdown_button.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/panel.h"
#include "ui/controls/sliders/setting_slider.h"
#include "app/reader/settings/controls/slot_map.h"
#include "app/reader/settings/controls/preset_card.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/paging.h"
#include <QStackedWidget>
#include <QVBoxLayout>

namespace kobalt::ui {
class InterfaceLabel;
}

#include "appearance_types.h"
#include "app/reader/settings/controls/strip_size_control.h"

namespace kobalt {
class ReaderSession;
}

namespace kobalt::reader {
class AppearanceController;
class AppearanceSheet;

struct AppearancePanelInputs
{
    bool phone = false;
    bool sideButtons = false, reverseLandscapeButtons = false;
    bool automaticRotationAvailable = false;
    bool systemRotation = false;
};

class TextPresetSection;

// The existing pages own the controls. Reader keeps preview and apply policy.
class AppearancePanel
{
public:
    AppearancePanel(const AppearanceLayout &layout, const AppearancePanelInputs &inputs);
    void installHeaderFooter(QWidget *custom, QVBoxLayout *customRows, bool phone);
    void installPresets(AppearanceSheet &sheet);
    void showPhonePreset(bool phone);
    TextPresetSection &presetSection() const;
    QString fontFamily() const;
    void onFontRequested(QObject *context, const std::function<void()> &requested);
    // Offers quarter-point text sizes and line spacing below 100%, or the
    // normal steps. A saved value outside the normal choices stays as it is.
    void setFineTypography(bool enabled);
    void bindTypography(QObject *context, AppearanceController &appearanceEdit);
    void syncTypography(ReaderSession &settings,
                        const std::function<void(const ui::SampleAppearance &)> &updateSample,
                        const std::function<void()> &fit);
    void bindMargins(QObject *context,
                     const std::function<void(AppearancePreview::Axis)> &adjusting,
                     const std::function<void()> &changed);
    int horizontalMargin() const;
    int verticalMargin() const;
    bool adjustingMargins() const;
    void bindRotation(QObject *context, const std::function<void(int)> &rotate,
                      const std::function<void()> &automatic,
                      const std::function<void()> &toggleLock);
    bool isRotationControl(QPushButton *button) const;
    void syncRotation(bool locked, bool automatic, int manual);
    void onHeaderFooterRequested(QObject *context, const std::function<void()> &requested);
    void onPresetChosen(QObject *context, const std::function<void(headerfooter::Preset)> &chosen);
    void onSlotChosen(const std::function<void(int)> &chosen);
    void bindSizes(const std::function<void(int)> &padding,
                   const std::function<void(bool, int)> &size);
    void bindProgress(QObject *context,
                      const std::function<void(const std::function<void(headerfooter::Layout &)> &)>
                              &editCustom);
    void syncHeaderFooter(const headerfooter::Layout &current, const headerfooter::Layout &custom,
                          headerfooter::Preset chromePreset, bool modified);
    void syncSlots(const headerfooter::Layout &current, const headerfooter::Values &values,
                   qreal fraction, const QVector<double> &ticks);
    bool slotsVisible() const;
    void setProgress(qreal fraction, const QVector<double> &ticks);
    void setBodyLayout(const ReadingPage::ReflowLayout &layout);
    void updateBattery(const headerfooter::Values &values);

private:
    TextPresetSection *presets = nullptr;
    ui::FontButton *fontButton = nullptr;
    ui::SettingSlider *opticalSizeSlider = nullptr, *sizeSlider = nullptr, *weightSlider = nullptr,
                      *variableWeightSlider = nullptr, *spacingSlider = nullptr,
                      *marginSlider = nullptr, *verticalMarginSlider = nullptr;
    QVector<QPushButton *> alignmentButtons, hyphenButtons, rotationButtons;
    QPushButton *autoRotateOption = nullptr, *lockRotationOption = nullptr;
    // Header and footer: the Layout row that opens its view, and the view's
    // presets and controls, built only when the layout has its rows.
    ui::DropdownButton *headerFooterRow = nullptr;
    SlotMap *slotMap = nullptr;
    ui::InterfaceLabel *slotHint = nullptr;
    QVector<PresetCard *> presetCards;
    StripSizeControl *headerSizeControl = nullptr, *footerSizeControl = nullptr,
                     *paddingControl = nullptr;
    QVector<QPushButton *> progressBarButtons;
    QPushButton *progressTicksButton = nullptr;
};
} // namespace kobalt::reader
