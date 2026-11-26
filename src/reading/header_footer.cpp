#include "header_footer.h"
#include "remaining_time.h"
#include "reading_progress.h"
#include "support/percentage_text.h"

#include <QJsonArray>
#include <utility>

namespace kobalt::headerfooter {
QString pageTotal(int pages, bool estimated)
{
    return estimated ? strings::get("common.estimated_total").arg(pages) : QString::number(pages);
}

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

QString pageFraction(int page, int pages, bool estimated, bool useScreens)
{
    return pages > 0 ? screenLabel(strings::get("common.page_fraction")
                                           .arg(page)
                                           .arg(pageTotal(pages, estimated)),
                                   useScreens)
                     : QString();
}

// A standalone estimate remains approximate while reading history accumulates.
QString timeLeft(qint64 milliseconds, bool learningPace, bool approximate)
{
    if (milliseconds < 0)
        return learningPace ? strings::get("header_footer.learning_pace") : QString();
    if (approximate) {
        const auto duration = remainingTime::approximateDuration(milliseconds);
        return duration.isEmpty() ? QString()
                                  : strings::get("header_footer.time_left").arg(duration);
    }
    const qint64 minutes = qMax<qint64>(1, (milliseconds + 30000) / 60000);
    const auto time = minutes < 60
            ? strings::get("stats.duration_minutes").arg(minutes)
            : strings::get("stats.duration_hours").arg(minutes / 60).arg(minutes % 60);
    const auto result = strings::get("header_footer.time_left").arg(time);
    return learningPace ? strings::get("stats.approximate_time").arg(result) : result;
}

// What a page field shows while chapter mode has no page numbers yet. An
// estimate replaces it, and the count of the whole book replaces that.
QString calculating()
{
    return strings::get("header_footer.calculating");
}

QString pagesLeft(int count, bool useScreens, bool estimated = false)
{
    return strings::get("header_footer.pages_left")
            .arg(pageTotal(count, estimated), remainingScreenUnit(count, useScreens));
}

// A percent that is known, or nothing.
QString percent(qint64 tenths, bool decimal)
{
    if (tenths < 0)
        return {};
    return decimal ? strings::percentage(tenths / 10.0, 1) : strings::percentage(tenths / 10);
}

QString percentDone(int page, int pages, bool decimal)
{
    if (pages <= 0)
        return {};
    // Keep the existing page count and round down at the selected precision.
    // Integer arithmetic avoids rounding a penultimate page up to 100.0%.
    const qint64 tenths = 1000 * qint64(qBound(1, page, pages)) / pages;
    return percent(tenths, decimal);
}

// Beside a name the page reads 5 of 33, so the slash does not compete with
// the dot between the two parts.
QString pageOf(int page, int pages, bool estimated, bool useScreens)
{
    return pages > 0 ? screenLabel(strings::get("header_footer.page_of")
                                           .arg(page)
                                           .arg(pageTotal(pages, estimated)),
                                   useScreens)
                     : QString();
}

QString milliseconds(qint64 value)
{
    return value >= 0 ? strings::get("header_footer.milliseconds").arg(value) : QString();
}

// The last turn time, then the layout: fast while the engine lays out a
// chapter at a time, with the progress or failure of the whole book, and
// full once it has the whole book, with how long that took.
QString bookStatus(const Values &values)
{
    QString detail;
    if (values.wholeBook) {
        if (values.wholeBookMilliseconds >= 0) {
            const double seconds = values.wholeBookMilliseconds / 1000.0;
            detail = strings::get("header_footer.status.seconds")
                             .arg(QString::number(seconds, 'f', seconds < 10 ? 1 : 0));
        }
    } else if (values.wholeBookFailed) {
        detail = strings::get("header_footer.status.failed");
    } else if (values.wholeBookPercent >= 0) {
        detail = strings::percentage(values.wholeBookPercent);
    }
    const auto mode = strings::get(values.wholeBook ? "header_footer.status.full"
                                                    : "header_footer.status.fast");
    const auto layout =
            strings::get("header_footer.status.layout")
                    .arg(detail.isEmpty() ? mode
                                          : strings::get("header_footer.status.with_detail")
                                                    .arg(mode, detail));
    if (values.pageTurnMilliseconds < 0)
        return layout;
    return strings::get("header_footer.status.parts")
            .arg(strings::get("header_footer.status.turn").arg(values.pageTurnMilliseconds),
                 layout);
}

QString joined(const QString &name, const QString &position)
{
    if (name.isEmpty() || position.isEmpty())
        return name.isEmpty() ? position : name;
    return strings::get("reader.chapter_position").arg(name, position);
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

Content content(Field field, const Values &values, bool uppercase)
{
    Content result;
    switch (field) {
    case Field::Nothing:
        break;
    case Field::BookTitle:
        result.text = values.title;
        break;
    case Field::Author:
        result.text = values.author;
        break;
    case Field::Chapter:
        result.text = values.chapter;
        break;
    case Field::ChapterPage:
        result.text = values.percentTenths >= 0 || values.chapterPagesPending
                ? calculating()
                : pageFraction(values.chapterPage, values.chapterPages,
                               values.chapterPagesEstimated, values.useScreens);
        break;
    case Field::BookPage:
        result.text = values.percentTenths >= 0
                ? calculating()
                : pageFraction(values.page, values.pages, values.pagesEstimated, values.useScreens);
        break;
    case Field::ChapterPagesLeft:
        if (values.percentTenths >= 0 || values.chapterPagesPending) {
            result.text = calculating();
        } else if (values.chapterPages > 0) {
            // The current page is still to be read, as in Stats: the last page shows 1.
            const int left = qMax(1, values.chapterPages - values.chapterPage + 1);
            result.text = pagesLeft(left, values.useScreens);
        }
        break;
    case Field::BookPagesLeft:
        if (values.percentTenths >= 0) {
            result.text = calculating();
        } else if (values.pages > 0) {
            const int left = qMax(0, values.pages - qMax(1, values.page) + 1);
            result.text = pagesLeft(left, values.useScreens, values.pagesEstimated);
        }
        break;
    case Field::ChapterAndPage:
        result.chapterTitle = values.chapter;
        result.chapterPosition = values.percentTenths >= 0 || values.chapterPagesPending
                ? calculating()
                : pageOf(values.chapterPage, values.chapterPages, values.chapterPagesEstimated,
                         values.useScreens);
        result.text = joined(result.chapterTitle, result.chapterPosition);
        break;
    case Field::TitleAndPage:
        result.text = joined(values.title,
                             values.percentTenths >= 0
                                     ? calculating()
                                     : pageOf(values.page, values.pages, values.pagesEstimated,
                                              values.useScreens));
        break;
    case Field::BatteryPercentOnly:
    case Field::BatteryPercent:
    case Field::Battery:
    case Field::BatteryWarning:
        if (field == Field::BatteryWarning
            && (values.battery < 0 || values.battery >= batteryWarningBelow))
            break;
        if (values.deviceStatus) {
            if (field != Field::Battery && values.battery >= 0)
                result.text = strings::percentage(values.battery);
            result.batteryIcon = field != Field::BatteryPercentOnly;
            result.battery = values.battery;
            result.charging = values.charging;
        }
        break;
    case Field::Time:
        // The time is useful on every host; only the battery is device status.
        result.text = values.time;
        break;
    case Field::ChapterTimeLeft:
        result.text =
                timeLeft(values.chapterMilliseconds, values.learningPace, values.approximateTime);
        break;
    case Field::BookTimeLeft:
        result.text =
                timeLeft(values.bookMilliseconds, values.learningPace, values.approximateTime);
        break;
    case Field::ChapterPercent:
        if (!values.chapterPagesPending)
            result.text = values.percentTenths >= 0
                    ? percent(values.chapterPercentTenths, values.decimalPercentages)
                    : percentDone(values.chapterPage, values.chapterPages,
                                  values.decimalPercentages);
        break;
    case Field::BookPercent:
        result.text = values.percentTenths >= 0
                ? percent(values.percentTenths, values.decimalPercentages)
                : percentDone(values.page, values.pages, values.decimalPercentages);
        break;
    case Field::PageTurnTime:
        result.text = milliseconds(values.pageTurnMilliseconds);
        break;
    case Field::ChapterLoadTime:
        result.text = milliseconds(values.chapterLoadMilliseconds);
        break;
    case Field::BookStatus:
        result.text = bookStatus(values);
        break;
    }
    if (field == Field::BookPercent && !values.matterPage.isEmpty())
        result.text = percent(values.page <= 0 ? 0 : 1000, values.decimalPercentages);
    const auto label = values.printedPage.isEmpty()
            ? screenLabel(values.matterPage, values.useScreens)
            : values.printedPage;
    if (!label.isEmpty() && (field == Field::BookPage || field == Field::TitleAndPage)) {
        result.text = field == Field::BookPage
                ? label
                : joined(uppercase ? values.title.toUpper() : values.title, label);
        return result;
    }
    if (uppercase) {
        result.text = result.text.toUpper();
        result.chapterTitle = result.chapterTitle.toUpper();
        result.chapterPosition = result.chapterPosition.toUpper();
    }
    return result;
}

bool pageCount(Field field)
{
    return field == Field::ChapterPage || field == Field::BookPage;
}

QString fieldLabel(Field field, bool useScreens)
{
    switch (field) {
    case Field::Nothing:
        return strings::get("header_footer.field.nothing");
    case Field::BookTitle:
        return strings::get("header_footer.field.title");
    case Field::Author:
        return strings::get("header_footer.field.author");
    case Field::Chapter:
        return strings::get("header_footer.field.chapter");
    case Field::ChapterPage:
        return strings::get(useScreens ? "header_footer.field.chapter_screen"
                                       : "header_footer.field.chapter_page");
    case Field::BookPage:
        return strings::get("header_footer.field.book_page");
    case Field::ChapterPagesLeft:
        return strings::get(useScreens ? "header_footer.field.chapter_screens_left"
                                       : "header_footer.field.chapter_pages_left");
    case Field::BookPagesLeft:
        return strings::get(useScreens ? "header_footer.field.book_screens_left"
                                       : "header_footer.field.book_pages_left");
    case Field::ChapterAndPage:
        return strings::get(useScreens ? "header_footer.field.chapter_and_screen"
                                       : "header_footer.field.chapter_and_page");
    case Field::TitleAndPage:
        return strings::get("header_footer.field.title_and_page");
    case Field::BatteryPercentOnly:
        return strings::get("header_footer.field.battery_percent_only");
    case Field::BatteryPercent:
        return strings::get("header_footer.field.battery_percent");
    case Field::Battery:
        return strings::get("header_footer.field.battery");
    case Field::Time:
        return strings::get("header_footer.field.time");
    case Field::ChapterTimeLeft:
        return strings::get("header_footer.field.chapter_time_left");
    case Field::BookTimeLeft:
        return strings::get("header_footer.field.book_time_left");
    case Field::ChapterPercent:
        return strings::get("header_footer.field.chapter_percent");
    case Field::BookPercent:
        return strings::get("header_footer.field.book_percent");
    case Field::BatteryWarning:
        return strings::get("header_footer.field.battery_warning");
    case Field::PageTurnTime:
        return strings::get("header_footer.field.page_turn_time");
    case Field::ChapterLoadTime:
        return strings::get("header_footer.field.chapter_load_time");
    case Field::BookStatus:
        return strings::get("header_footer.field.book_status");
    }
    return {};
}

QString fieldDescription(Field field)
{
    switch (field) {
    case Field::BatteryWarning:
        return strings::get("header_footer.field_description.battery_warning")
                .arg(strings::percentArgument(batteryWarningBelow));
    case Field::ChapterTimeLeft:
    case Field::BookTimeLeft:
        return strings::get("header_footer.field_description.time_left");
    case Field::BookStatus:
        return strings::get("header_footer.field_description.book_status");
    default:
        return {};
    }
}

QString slotLabel(int slot)
{
    static const char *const keys[slotCount] = { strings::key("header_footer.slot.top_left"),
                                                 strings::key("header_footer.slot.top_center"),
                                                 strings::key("header_footer.slot.top_right"),
                                                 strings::key("header_footer.slot.bottom_left"),
                                                 strings::key("header_footer.slot.bottom_center"),
                                                 strings::key("header_footer.slot.bottom_right") };
    return slot >= 0 && slot < slotCount ? strings::get(keys[slot]) : QString();
}

QString presetLabel(Preset preset)
{
    switch (preset) {
    case Preset::Default:
        return strings::get("header_footer.preset.default");
    case Preset::AlternativeA:
        return strings::get("header_footer.preset.alternative_a");
    case Preset::AlternativeB:
        return strings::get("header_footer.preset.alternative_b");
    case Preset::Phone:
        return strings::get("header_footer.preset.phone");
    case Preset::Custom:
        return strings::get("header_footer.preset.custom");
    }
    return {};
}
} // namespace kobalt::headerfooter
