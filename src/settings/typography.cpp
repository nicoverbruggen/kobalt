#include "typography.h"

namespace kobalt::appearance {
QJsonObject normalizationSettings(const QJsonObject &settings)
{
    auto result = beautifierSettings(settings);
    const bool legacy = settings.value("avoid_wasteful_styling").toBool(true);
    result["normalize_page_margins"] = settings.value("normalize_page_margins").toBool(legacy);
    result["reduce_chapter_spacing"] = settings.value("reduce_chapter_spacing").toBool(legacy);
    result["normalize_text_colors"] = settings.value("normalize_text_colors").toBool(false);
    result["normalize_light_weights"] = settings.value("normalize_light_weights").toBool(false);
    result["normalize_blank_pages"] = settings.value("normalize_blank_pages").toBool(false);
    result["normalize_wrapper_margins"] = settings.value("normalize_wrapper_margins").toBool(false);
    result["normalize_body_font_size"] = settings.value("normalize_body_font_size").toBool(true);
    return result;
}

QJsonObject normalizationPresetSettings(const QString &preset)
{
    QJsonObject result;
    for (int i = 0; i < int(normalizationKeys.size()); ++i)
        result[normalizationKeys[i]] = preset == "full" || i < 3;
    result[normalizationPresetKey] = preset;
    return result;
}

QString normalizationPreset(const QJsonObject &settings)
{
    if (settings.value(normalizationPresetKey) == QStringLiteral("custom"))
        return QStringLiteral("custom");
    const auto rules = normalizationSettings(settings);
    for (const auto *preset : { "recommended", "full" }) {
        auto expected = normalizationPresetSettings(preset);
        expected.remove(normalizationPresetKey);
        if (rules == expected)
            return QString::fromLatin1(preset);
    }
    return QStringLiteral("custom");
}
} // namespace kobalt::appearance
