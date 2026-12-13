#pragma once
#include "ui/style/font_preview.h"
#include <QString>

namespace kobalt::reader {
// What the Text panel and the All presets screen show of one preset.
struct TextPresetView
{
    QString id, name;
    // The size and spacing caption, such as "11 PT · 150%".
    QString detail;
    ui::FontPreviewSource font;
    // The preset's thickness steps, and its variable weight when the font
    // has a weight axis, so the card's sample is as heavy as the page text.
    int thickness = 0, axisWeight = 0;

    bool operator==(const TextPresetView &other) const
    {
        return id == other.id && name == other.name && detail == other.detail
                && font.family == other.font.family && font.files == other.font.files
                && font.identity == other.font.identity && thickness == other.thickness
                && axisWeight == other.axisWeight;
    }

    bool operator!=(const TextPresetView &other) const { return !(*this == other); }
};
} // namespace kobalt::reader
