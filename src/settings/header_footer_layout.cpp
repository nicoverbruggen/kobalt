#include "header_footer_layout.h"

#include <QJsonArray>
#include <utility>

namespace kobalt::headerfooter {
namespace {
QString savedSize(int size, bool enabled)
{
    if (!enabled)
        return QStringLiteral("off");
    return size >= largeSize     ? QStringLiteral("large")
            : size >= mediumSize ? QStringLiteral("medium")
                                 : QStringLiteral("small");
}

void readSize(const QJsonObject &object, const char *legacyKey, const char *pixelsKey, int &size,
              bool &enabled)
{
    const auto legacy = object.value(legacyKey).toString();
    if (legacy == "off" || legacy == "small" || legacy == "medium" || legacy == "large") {
        size = legacySize(legacy);
        enabled = legacy != "off";
    }
    const auto pixels = object.value(pixelsKey);
    const double value = pixels.toDouble(-1);
    if (pixels.isDouble() && value >= smallSize && value <= maximumSize && value == int(value))
        size = int(value);
}

bool anything(const Layout &layout, int first)
{
    for (int slot = first; slot < first + 3; ++slot)
        if (layout.slotFields[slot] != Field::Nothing)
            return true;
    return false;
}

} // namespace

int legacySize(const QString &value)
{
    return value == "large" ? largeSize : value == "medium" ? mediumSize : smallSize;
}

bool Layout::header() const
{
    return headerEnabled && anything(*this, 0);
}

bool Layout::footer() const
{
    return footerEnabled && anything(*this, 3);
}

SlotOptions Layout::slotOptions(int slot) const
{
    return { uppercase[slot], alignToMargin[slot], greyscale[slot] };
}

void Layout::setSlotOptions(int slot, SlotOptions options)
{
    uppercase[slot] = options.uppercase;
    alignToMargin[slot] = slot % 3 != 1 && options.alignToMargin;
    greyscale[slot] = options.greyscale;
}

bool Layout::operator==(const Layout &other) const
{
    return slotFields == other.slotFields && headerSize == other.headerSize
            && stripPadding == other.stripPadding && footerSize == other.footerSize
            && headerEnabled == other.headerEnabled && footerEnabled == other.footerEnabled
            && uppercase == other.uppercase && alignToMargin == other.alignToMargin
            && greyscale == other.greyscale && progressBar == other.progressBar
            && progressBarTop == other.progressBarTop && progressTicks == other.progressTicks;
}

Layout presetLayout(Preset preset)
{
    Layout layout;
    switch (preset) {
    case Preset::Default:
    case Preset::Custom:
        layout.slotFields = { Field::Time,    Field::Chapter,
                              Field::Nothing, Field::ChapterPagesLeft,
                              Field::Nothing, Field::BookPercent };
        layout.uppercase.fill(false);
        layout.uppercase[1] = true;
        layout.progressBar = false;
        break;
    case Preset::Phone:
        layout.slotFields = { Field::Nothing,          Field::Nothing, Field::Nothing,
                              Field::ChapterPagesLeft, Field::Nothing, Field::BookPercent };
        layout.headerEnabled = false;
        layout.uppercase.fill(false);
        layout.progressBar = false;
        break;
    case Preset::AlternativeA:
        layout.slotFields = { Field::Time,    Field::ChapterAndPage, Field::Nothing,
                              Field::Nothing, Field::TitleAndPage,   Field::Nothing };
        break;
    case Preset::AlternativeB:
        layout.slotFields = { Field::Nothing,          Field::Time,    Field::Nothing,
                              Field::ChapterPagesLeft, Field::Nothing, Field::BookPercent };
        layout.uppercase.fill(false);
        layout.progressBar = false;
        break;
    }
    return layout;
}

QString presetValue(Preset preset)
{
    switch (preset) {
    case Preset::Default:
        return QStringLiteral("default");
    case Preset::AlternativeA:
        return QStringLiteral("alternative_a");
    case Preset::AlternativeB:
        return QStringLiteral("alternative_b");
    case Preset::Phone:
        return QStringLiteral("phone");
    case Preset::Custom:
        return QStringLiteral("custom");
    }
    return QStringLiteral("default");
}

Preset preset(const QString &value)
{
    for (const auto preset : presets)
        if (presetValue(preset) == value)
            return preset;
    return Preset::Default;
}

QString fieldValue(Field field)
{
    switch (field) {
    case Field::Nothing:
        return QStringLiteral("nothing");
    case Field::BookTitle:
        return QStringLiteral("title");
    case Field::Author:
        return QStringLiteral("author");
    case Field::Chapter:
        return QStringLiteral("chapter");
    case Field::ChapterPage:
        return QStringLiteral("chapter_page");
    case Field::BookPage:
        return QStringLiteral("book_page");
    case Field::ChapterPagesLeft:
        return QStringLiteral("chapter_pages_left");
    case Field::BookPagesLeft:
        return QStringLiteral("book_pages_left");
    case Field::ChapterAndPage:
        return QStringLiteral("chapter_and_page");
    case Field::TitleAndPage:
        return QStringLiteral("title_and_page");
    case Field::BatteryPercentOnly:
        return QStringLiteral("battery_percent_only");
    case Field::BatteryPercent:
        return QStringLiteral("battery_percent");
    case Field::Battery:
        return QStringLiteral("battery");
    case Field::Time:
        return QStringLiteral("time");
    case Field::ChapterTimeLeft:
        return QStringLiteral("chapter_time_left");
    case Field::BookTimeLeft:
        return QStringLiteral("book_time_left");
    case Field::ChapterPercent:
        return QStringLiteral("chapter_percent");
    case Field::BookPercent:
        return QStringLiteral("book_percent");
    case Field::BatteryWarning:
        return QStringLiteral("battery_warning");
    case Field::PageTurnTime:
        return QStringLiteral("page_turn_time");
    case Field::ChapterLoadTime:
        return QStringLiteral("chapter_load_time");
    case Field::BookStatus:
        return QStringLiteral("book_status");
    }
    return QStringLiteral("nothing");
}

Field field(const QString &value)
{
    for (const auto field : fields)
        if (fieldValue(field) == value)
            return field;
    return Field::Nothing;
}

QJsonObject toJson(const Layout &layout)
{
    QJsonObject object;
    static const char *const names[slotCount] = { "top_left",    "top_center",    "top_right",
                                                  "bottom_left", "bottom_center", "bottom_right" };
    for (int slot = 0; slot < slotCount; ++slot)
        object[names[slot]] = fieldValue(layout.slotFields[slot]);
    object["header_size"] = savedSize(layout.headerSize, layout.headerEnabled);
    object["footer_size"] = savedSize(layout.footerSize, layout.footerEnabled);
    object["strip_padding"] = layout.stripPadding;
    object["header_font_size"] = layout.headerSize;
    object["footer_font_size"] = layout.footerSize;
    QJsonArray uppercase;
    for (const bool value : layout.uppercase)
        uppercase.append(value);
    object["uppercase"] = uppercase;
    for (const auto &entry : { std::make_pair("align_to_margin", &layout.alignToMargin),
                               std::make_pair("greyscale", &layout.greyscale) }) {
        QJsonArray flags;
        for (bool value : *entry.second)
            flags.append(value);
        object[entry.first] = flags;
    }
    object["progress_bar"] = layout.progressBar;
    // Optional. Older builds ignore it and draw the bar at the bottom.
    object["progress_bar_position"] = QString::fromLatin1(layout.progressBarTop ? "top" : "bottom");
    // Optional. Older builds ignore it and draw no ticks.
    object["progress_bar_ticks"] = layout.progressTicks;
    return object;
}

Layout fromJson(const QJsonObject &object, const Layout &fallback)
{
    auto layout = fallback;
    static const char *const names[slotCount] = { "top_left",    "top_center",    "top_right",
                                                  "bottom_left", "bottom_center", "bottom_right" };
    for (int slot = 0; slot < slotCount; ++slot)
        if (object.value(names[slot]).isString())
            layout.slotFields[slot] = field(object.value(names[slot]).toString());
    layout.stripPadding =
            qBound(0, object.value("strip_padding").toInt(layout.stripPadding), maximumExtraHeight);
    readSize(object, "header_size", "header_font_size", layout.headerSize, layout.headerEnabled);
    readSize(object, "footer_size", "footer_font_size", layout.footerSize, layout.footerEnabled);
    // One value per slot. A single value applies to every slot.
    const auto uppercase = object.value("uppercase");
    if (uppercase.isBool())
        layout.uppercase.fill(uppercase.toBool());
    else if (uppercase.isArray())
        for (int slot = 0; slot < slotCount && slot < uppercase.toArray().size(); ++slot)
            if (uppercase.toArray().at(slot).isBool())
                layout.uppercase[slot] = uppercase.toArray().at(slot).toBool();
    const auto alignToMargin = object.value("align_to_margin").toArray();
    const auto greyscale = object.value("greyscale").toArray();
    for (int slot = 0; slot < slotCount; ++slot) {
        auto options = layout.slotOptions(slot);
        if (slot < alignToMargin.size())
            options.alignToMargin = alignToMargin.at(slot).toBool(options.alignToMargin);
        if (slot < greyscale.size())
            options.greyscale = greyscale.at(slot).toBool(options.greyscale);
        layout.setSlotOptions(slot, options);
    }
    layout.progressBar = object.value("progress_bar").toBool(fallback.progressBar);
    const auto position = object.value("progress_bar_position").toString();
    if (position == "top" || position == "bottom")
        layout.progressBarTop = position == "top";
    layout.progressTicks = object.value("progress_bar_ticks").toBool(fallback.progressTicks);
    return layout;
}

Layout legacyLayout(const QJsonObject &preferences)
{
    Layout layout;
    layout.slotFields = { Field::Time,    Field::Chapter,  Field::ChapterPage,
                          Field::Nothing, Field::BookPage, Field::Nothing };
    const bool header = preferences.value("show_header").toBool(true);
    const bool clock = preferences.value("show_clock").toBool(true);
    layout.slotFields[0] = clock ? Field::Time : Field::Nothing;
    if (!header) {
        // The old clock kept a strip of its own when the header was off.
        layout.slotFields[1] = layout.slotFields[2] = Field::Nothing;
    }
    // Old sizes were never Off; visibility had its own setting.
    const auto shownSize = [&preferences](const char *key) {
        const auto value = preferences.value(key).toString();
        return value == "medium" || value == "large" ? value : QStringLiteral("small");
    };
    layout.headerEnabled = header || clock;
    layout.footerEnabled = preferences.value("show_footer").toBool(true);
    layout.headerSize = legacySize(shownSize("header_text_size"));
    layout.footerSize = legacySize(shownSize("footer_text_size"));
    layout.progressBar = preferences.value("show_progress_bar").toBool(true);
    return layout;
}

Layout customLayout(const QJsonObject &preferences, const Layout &fallback)
{
    return preferences.value(customKey).isObject()
            ? fromJson(preferences.value(customKey).toObject(), fallback)
            : fallback;
}

static Selection selectLayout(const QJsonObject &preferences)
{
    Selection selection;
    if (preferences.value(presetKey).isString()) {
        selection.preset = preset(preferences.value(presetKey).toString());
        selection.layout = selection.preset == Preset::Custom
                ? customLayout(preferences, presetLayout(Preset::Default))
                : presetLayout(selection.preset);
        return selection;
    }
    const auto legacy = legacyLayout(preferences);
    if (legacy == legacyLayout({})) {
        selection.layout = presetLayout(Preset::Default);
        // Explicit Small used to look identical to an unset size.
        if (preferences.value("header_text_size") == QStringLiteral("small"))
            selection.layout.headerSize = smallSize;
        if (preferences.value("footer_text_size") == QStringLiteral("small"))
            selection.layout.footerSize = smallSize;
        return selection;
    }
    selection.preset = Preset::Custom;
    selection.layout = customLayout(preferences, legacy);
    return selection;
}

QJsonObject textSettings(const Layout &layout)
{
    QJsonObject result;
    result["header_size"] = savedSize(layout.headerSize, layout.headerEnabled);
    result["footer_size"] = savedSize(layout.footerSize, layout.footerEnabled);
    result["strip_padding"] = layout.stripPadding;
    result["header_font_size"] = layout.headerSize;
    result["footer_font_size"] = layout.footerSize;
    return result;
}

Selection select(const QJsonObject &preferences, bool phone)
{
    auto selection = selectLayout(preferences);
    bool explicitLayout = false;
    for (const auto *key :
         { presetKey, customKey, textKey, "show_header", "show_footer", "show_clock",
           "show_progress_bar", "header_text_size", "footer_text_size" })
        explicitLayout |= preferences.contains(key);
    if (phone && !explicitLayout) {
        selection.preset = Preset::Phone;
        selection.layout = presetLayout(Preset::Phone);
    }
    const auto text = preferences.value(textKey).toObject();
    selection.layout.stripPadding =
            qBound(0, text.value("strip_padding").toInt(selection.layout.stripPadding),
                   maximumExtraHeight);
    readSize(text, "header_size", "header_font_size", selection.layout.headerSize,
             selection.layout.headerEnabled);
    readSize(text, "footer_size", "footer_font_size", selection.layout.footerSize,
             selection.layout.footerEnabled);
    return selection;
}
} // namespace kobalt::headerfooter
