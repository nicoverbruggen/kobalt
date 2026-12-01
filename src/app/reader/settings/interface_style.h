#pragma once
#include <QJsonObject>
#include "platform/api/reader_brand.h"
#include "ui/controls/icons.h"

namespace kobalt::reader {
struct InterfaceStyle
{
    QString mainFace;
    ui::IconStyle icons = ui::IconStyle::Plain;
    ui::IconColor iconColor = ui::IconColor::Monochrome;
    QString palette = QStringLiteral("grayscale");
};

inline ui::IconColor displayIconColor(ui::IconColor choice, bool colorDisplay, ReaderBrand brand,
                                      const QString &palette = {})
{
    if (!colorDisplay)
        return ui::IconColor::Monochrome;
    if (choice == ui::IconColor::Default) {
        if (palette == "sage")
            return ui::IconColor::Sage;
        if (palette == "sepia")
            return ui::IconColor::Sepia;
        if (brand == ReaderBrand::Kobo)
            return ui::IconColor::NickelRed;
        if (brand == ReaderBrand::Tolino)
            return ui::IconColor::NickelBlue;
    }
    return choice;
}

inline InterfaceStyle themePreset(const QString &id)
{
    InterfaceStyle style;
    if (id == "playful") {
        style.mainFace = QStringLiteral("Kalam");
        style.icons = ui::IconStyle::Tiles;
        style.iconColor = ui::IconColor::Variety;
        style.palette = QStringLiteral("blue");
    } else if (id == "notebook") {
        style.mainFace = QStringLiteral("Playpen Sans");
        style.iconColor = ui::IconColor::Variety;
        style.palette = QStringLiteral("blue");
    }
    return style;
}

inline QString savedThemeId(const QJsonObject &preferences)
{
    const auto id = preferences.value("ui_theme").toString();
    if (id == "classic" || id == "playful" || id == "notebook" || id == "custom")
        return id;
    if (preferences.value("playful_theme").toBool())
        return QStringLiteral("playful");
    // The prototype's font override and colorful icons are custom choices.
    return preferences.value("ui_font_face").toString().isEmpty()
                    && !preferences.value("ui_colorful_icons").toBool()
            ? QStringLiteral("classic")
            : QStringLiteral("custom");
}

inline InterfaceStyle customInterfaceStyle(const QJsonObject &preferences)
{
    InterfaceStyle style;
    style.mainFace = preferences.value("ui_font_face").toString();
    const auto savedStyle =
            preferences.value("ui_icon_style")
                    .toString(preferences.value("ui_colorful_icons").toBool() ? "pastel"
                                                                              : "default");
    style.icons = ui::iconStyleFromId(savedStyle);
    // Older profiles stored both choices in ui_icon_style.
    const auto legacyColor = savedStyle == "pastel" || savedStyle == "rings" ? "color" : savedStyle;
    const auto legacyChoice = ui::iconColorFromId(legacyColor);
    const auto fallback = legacyChoice == ui::IconColor::Default ? style.iconColor : legacyChoice;
    style.iconColor = ui::iconColorFromId(
            preferences.value("ui_icon_color").toString(ui::iconColorId(fallback)));
    style.palette = preferences.value("ui_palette").toString("grayscale");
    if (style.palette == "plum")
        style.palette = QStringLiteral("grayscale");
    return style;
}

inline InterfaceStyle savedInterfaceStyle(const QJsonObject &preferences)
{
    const auto id = savedThemeId(preferences);
    return id == "custom" ? customInterfaceStyle(preferences) : themePreset(id);
}
} // namespace kobalt::reader
