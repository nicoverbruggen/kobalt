#pragma once
#include "app/reader/settings/preference_checks.h"
#include <array>
#include <functional>

class QWidget;
class QBoxLayout;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
class SettingsPanel;

class NitpicksPage
{
public:
    NitpicksPage() = default;
    NitpicksPage(const NitpicksPage &) = delete;
    NitpicksPage &operator=(const NitpicksPage &) = delete;

    struct Actions
    {
        std::function<void()> menuGesture, swipeLimits, refreshStrength;
    };

    struct Bindings
    {
        Actions reader;
        std::function<void()> secondaryNumbers, percentageFormat, timeRemainingFormat,
                menuReadingTime;
    } actions;

    // The owning panel presents the format sheets and clears the bindings on detach.
    void bind(const Actions &reader, SettingsPanel &panel);

    struct Draft
    {
        bool publisherPages = false, sideloadedFirst = false, hideOpeningCover = false;
        QString timeRemainingFormat, percentageFormat, secondaryNumbers, menuReadingTime;
        std::array<bool, preferenceCheckCount> checks{};
        void applyToPreferences(QJsonObject &next) const;
    };

    // The draft can be loaded, restored and saved without building the page.
    void load(const QJsonObject &preferences);
    void setDraft(Draft value);
    Draft draft() const;
    void restoreDefaults();
    bool sideloadedFirst() const;

    void build(QWidget *page, bool lightSupported, bool warmthSupported, bool strengthSupported);
    void showGesture(const QString &label, bool limitsActive);

    bool hasRefreshStrength() const { return refreshStrengthButton != nullptr; }

    void showRefreshStrength(bool visible, bool strong);

private:
    void showFormats();
    Draft values;
    std::array<ui::DescribedOption *, preferenceCheckCount> preferenceChecks{};
    ui::DescribedOption *addPreferenceCheck(QWidget *page, QBoxLayout *rows, PreferenceCheck id,
                                            const QString &descriptionOverride = {});
    ui::DescribedOption *publisherPageOption = nullptr, *sideloadedFontsFirstOption = nullptr,
                        *openingCoverOption = nullptr;
    ui::CaptionButton *refreshStrengthButton = nullptr, *menuGestureButton = nullptr,
                      *swipeLimitsButton = nullptr, *timeRemainingFormatButton = nullptr,
                      *percentageFormatButton = nullptr, *secondaryNumbersButton = nullptr,
                      *menuReadingTimeButton = nullptr;
};
} // namespace kobalt::reader
