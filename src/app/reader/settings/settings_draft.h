#pragma once
#include "settings_check.h"
#include "settings_panel.h"
#include "pages/theming_page.h"
#include "model/appearance.h"
#include "reading/swipe_limits.h"
#include "settings/page_navigation.h"
#include "settings/page_refresh.h"
#include "settings/reading_timeout.h"

namespace kobalt {
class ReaderSession;

namespace reader {
QStringList fallbackFontDefaults(const QStringList &families);

// One draft per Settings panel. Page controls can be built lazily or replaced
// while an edit is still pending.
struct SettingsDraft
{
    void loadTheme(const QJsonObject &preferences, const ReaderSession &session);
    void load(SettingsPanel &panel, const QJsonObject &preferences, const ReaderSession &session,
              const ReaderDisplay &display, bool hideBook);
    void load(SettingsPanel &panel, const QJsonObject &preferences, const QJsonObject &state,
              const QStringList &available, const QVector<ReadingFont> &catalog,
              const ReaderDisplay &display, bool hideBook);
    void loadTheme(const QJsonObject &preferences, const QStringList &available,
                   const QVector<ReadingFont> &catalog);
    void chooseFont(SettingsPanel &panel, const QString &key, QVector<ReadingFont> fonts,
                    const QStringList &available, const QStringList &nativeFamilies,
                    const QString &bookFace, bool sideloadedFirst,
                    std::function<void(const QString &, bool)> changed);
    void restoreDefaults(SettingsPanel &panel, bool canTurnOffWifi);
    void detach(SettingsPanel &panel);
    void attach(SettingsPanel &panel) const;
    QJsonObject preferencesForSave(const SettingsPanel &panel, const QJsonObject &preferences,
                                   const ReaderDisplay &display, const QJsonObject &rotation) const;
    appearance::Patch bookPatch(const QJsonObject &preferences, const SettingsPanel *panel) const;

    SettingsPanel::DraftSnapshot detached;
    SettingsCheck darkOption, animationOption, hideTabLabelsOption, zenModeOption,
            softerDividersOption, hideNonlinearOption, inpageFootnotesOption, bionicOption;
    int textSizePercent = 0; // Zero follows the platform size.
    swipeLimits::Limits limits;
    pageNavigation::MenuGesture menuGesture = pageNavigation::MenuGesture::Tap;
    bool landscapeColumns = false, chapterSpread = false;
    int columnSpacing = defaultColumnSpacingPercent;
    ScreenRefresh screenRefreshMode = ScreenRefresh::Smart;
    int readingTimeoutMinutes = readingTimeout::defaultMinutes;
    PageTurnRefreshStrength refreshStrength = PageTurnRefreshStrength::Standard;

    QJsonObject fallbackFaces;
    QString defaultFace;
    InterfaceStyle theme, customTheme;
    ThemingPage::Fonts fonts;
    bool restoringDefaults = false, restoringPresets = false, restoringBook = false;
};
} // namespace reader
} // namespace kobalt
