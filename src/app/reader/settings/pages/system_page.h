#pragma once
#include <QJsonObject>
#include <QStringList>
#include <functional>

class QWidget;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
class SettingsPanel;
struct SettingsPanelInputs;

class SystemPage
{
public:
    SystemPage() = default;
    SystemPage(const SystemPage &) = delete;
    SystemPage &operator=(const SystemPage &) = delete;

    struct Router
    {
        std::function<void()> hiddenFeatures, theming, nitpicks, powerSavings;
        std::function<void(bool)> automaticOpening, libraryVisibility;
        std::function<void()> confirmGrayscale;
        std::function<void()> showDebug;
    };

    struct Actions
    {
        std::function<void()> sleepScreen, sessionTimeout, webSearchProvider, rendering, pagination;
        std::function<void(bool)> debugChanged;
    };

    Actions actions;

    struct PowerSupport
    {
        bool wifiPowerSaver;
        bool readerStandby;
    };

    struct Draft
    {
        bool automaticOpening = false, showKobaltLibrary = false, saveWords = false;
        bool grayscale = false, grayscaleConfirmed = false;
        bool hideBookOnSleep = false, wifiPowerSaver = false, disableStandby = false, debug = false;
        QString webSearchProvider, rendering;
        QString pagination = QStringLiteral("default");
        bool preserveHiddenFast = false;

        // The host owns opening and Library visibility. Sleep privacy belongs to the book.
        void loadPreferences(const QJsonObject &preferences, PowerSupport power);
        void applyToPreferences(QJsonObject &next, PowerSupport power) const;
    };

    void build(QWidget *page, const SettingsPanelInputs &inputs, const Router &router);
    void buildPower(QWidget *page, const SettingsPanelInputs &inputs,
                    const std::function<void()> &battery,
                    const std::function<void()> &confirmStandby);

    // Setting Debug can refit the panel, so restore the controls only once the page is ready.
    void showDraft() { setDraft(initial); }

    // The reader can apply the draft before this page has been visited.
    void setDraft(Draft value);
    Draft draft() const;
    void restoreDefaults(bool wifiSupported);
    bool debugMode() const;

    void setAutomaticOpening(bool on);
    void enableAutomaticOpening(bool enabled);
    void setShowKobaltLibrary(bool on);
    void enableLibraryOption(bool enabled);
    void confirmDisableStandby();
    void confirmGrayscale();
    void focusGrayscale();
    void focusAutomaticOpening();
    void focusStandby();

    void showPowerManagement(bool visible);
    void showFeatures(const QStringList &labels, const QStringList &hidden, bool words);
    void showDictionaryOptions(bool hasStore, bool browserAvailable);
    void bindChoices(SettingsPanel &panel, const std::function<void()> &changed);
    static QString renderingModeLabel(const QString &mode);
    void showChoices();
    bool sleepScreenEnabled() const;
    void showSleep(const QString &timeout, const QString &design);

private:
    void showPowerDraft();
    Draft initial;
    ui::DescribedOption *automaticOpeningOption = nullptr, *showKobaltLibraryOption = nullptr,
                        *grayscaleOption = nullptr, *saveWordsOption = nullptr,
                        *hideBookOnSleepOption = nullptr, *wifiPowerSaverOption = nullptr,
                        *disableStandbyOption = nullptr, *debugModeOption = nullptr;
    ui::CaptionButton *sleepScreenButton = nullptr, *sessionTimeoutButton = nullptr,
                      *disabledFeaturesButton = nullptr, *webSearchProviderButton = nullptr,
                      *renderingButton = nullptr, *paginationButton = nullptr;
};
} // namespace kobalt::reader
