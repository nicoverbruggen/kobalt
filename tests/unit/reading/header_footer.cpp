#include "reading/header_footer.h"
#include "settings/preferences.h"
#include "support/reading_density.h"
#include "reading/remaining_time.h"
#include <limits>
#include "support/qt_compat.h"
#include "support/percentage_text.h"
#include "check.h"

#include <QLocale>
#include <algorithm>
#include <iterator>

using namespace kobalt;
using namespace kobalt::headerfooter;

// Checks header and footer layouts: defaults, legacy flags and sizes, the battery field, time-remaining text and round trips.
int main()
{
    QLocale::setDefault(QLocale::c());
    // Default keeps the chapter prominent and the footer free of a bar.
    const auto standard = presetLayout(Preset::Default);
    require(!standard.slotOptions(0).alignToMargin && !standard.slotOptions(0).greyscale,
            "New slot options must be off in existing presets");
    auto styled = standard;
    styled.setSlotOptions(0, { true, true, true });
    styled.setSlotOptions(1, { false, true, true });
    require(styled.slotOptions(0).alignToMargin && styled.slotOptions(0).greyscale
                    && !styled.slotOptions(1).alignToMargin && styled.slotOptions(1).greyscale
                    && !styled.slotOptions(2).greyscale
                    && fromJson(toJson(styled), standard) == styled,
            "Slot options are independent and only side slots align to margins");
    require(isPhoneScreen({ 720, 1600 }, 300) && isPhoneScreen({ 1600, 720 }, 300),
            "Phone detection changed with rotation");
    require(isPhoneScreen({ 1080, 2400 }, 450), "Phone detection ignored density");
    require(!isPhoneScreen({ 1072, 1448 }, 300) && !isPhoneScreen({ 1448, 1072 }, 300),
            "Six-inch reader detected as a phone");
    require(isPhoneScreen({ 824, 1648 }, 300), "BOOX Palma not detected as a phone");
    require(!isPhoneScreen({ 758, 1024 }, 212), "Six-inch 212 PPI reader detected as a phone");
    const auto phone = select({}, true);
    require(phone.preset == Preset::Phone && !phone.layout.header() && phone.layout.footer(),
            "Phone default did not remove the header");
    require(select(qt::object({ { presetKey, "default" } }), true).layout == standard,
            "Phone default replaced an explicit Kobalt preset");
    require(select(qt::object({ { "show_header", true } }), true).preset != Preset::Phone,
            "Phone default replaced legacy settings");

    require(standard.slotFields[0] == Field::Time && standard.slotFields[1] == Field::Chapter
                    && standard.slotFields[2] == Field::Nothing
                    && standard.slotFields[4] == Field::Nothing
                    && standard.slotFields[3] == Field::ChapterPagesLeft
                    && standard.slotFields[5] == Field::BookPercent,
            "Default does not show the clock, chapter, chapter pages left and book percentage");
    require(standard.uppercase[1] && !standard.progressBar && standard.headerSize == mediumSize
                    && standard.footerSize == mediumSize,
            "Default lost its uppercase chapter, hidden bar or medium sizes");
    const auto a = presetLayout(Preset::AlternativeA);
    require(a.slotFields[0] == Field::Time && a.slotFields[1] == Field::ChapterAndPage
                    && a.slotFields[4] == Field::TitleAndPage && a.uppercase[1] && a.uppercase[4]
                    && a.progressBar,
            "Alternative A does not centre a name and a position twice");
    const auto b = presetLayout(Preset::AlternativeB);
    require(b.slotFields[1] == Field::Time && b.slotFields[3] == Field::ChapterPagesLeft
                    && b.slotFields[5] == Field::BookPercent && !b.uppercase[3] && !b.progressBar,
            "Alternative B is not the quiet preset");

    // Values round-trip, and unknown values fall back instead of failing.
    for (const auto field : fields)
        require(headerfooter::field(fieldValue(field)) == field, "A field did not round-trip");
    for (const auto value : presets)
        require(preset(presetValue(value)) == value, "A preset did not round-trip");
    require(preset("missing") == Preset::Default
                    && headerfooter::field("missing") == Field::Nothing,
            "Unknown values did not fall back");
    auto edited = a;
    edited.slotFields[5] = Field::Battery;
    edited.headerEnabled = false;
    edited.headerSize = maximumSize;
    edited.uppercase[2] = false;
    require(fromJson(toJson(edited), standard) == edited, "A layout did not round-trip");
    auto lower = fromJson(qt::object({ { "uppercase", false } }), standard);
    require(!lower.uppercase[0] && !lower.uppercase[5],
            "A single uppercase value did not apply to every slot");
    const auto mixed = fromJson(qt::object({ { "uppercase", qt::array({ true, "invalid", false }) },
                                             { "align_to_margin", qt::array({ true, true, true }) },
                                             { "greyscale", qt::array({ false, true }) } }),
                                a);
    require(mixed.uppercase[0] && mixed.uppercase[1] && !mixed.uppercase[2] && mixed.uppercase[3]
                    && mixed.alignToMargin[0] && !mixed.alignToMargin[1] && mixed.alignToMargin[2]
                    && !mixed.greyscale[0] && mixed.greyscale[1] && !mixed.greyscale[2]
                    && fromJson(toJson(mixed), standard) == mixed,
            "Partial slot flags lost defaults or allowed margin alignment in the center");
    const auto partial =
            fromJson(qt::object({ { "top_left", "author" }, { "footer_size", "huge" } }), standard);
    require(partial.slotFields[0] == Field::Author && partial.slotFields[1] == Field::Chapter
                    && partial.footerSize == mediumSize,
            "Missing or invalid layout values did not keep the fallback");

    // Old presets map exactly; optional numeric sizes retain a disabled strip's last size.
    for (const auto name : { "small", "medium", "large", "off" }) {
        const auto loaded = fromJson(
                qt::object({ { "header_size", name }, { "footer_size", name } }), standard);
        require(loaded.headerSize == legacySize(name) && loaded.footerSize == legacySize(name)
                        && loaded.headerEnabled == (QString(name) != "off")
                        && loaded.footerEnabled == loaded.headerEnabled,
                "A legacy strip size changed on load");
    }
    for (int size = smallSize; size <= maximumSize; ++size) {
        auto numeric = standard;
        numeric.headerSize = size;
        numeric.footerSize = maximumSize - size + smallSize;
        numeric.headerEnabled = size % 2;
        require(fromJson(toJson(numeric), standard) == numeric,
                "Numeric or disabled sizes did not round-trip");
    }
    for (const QJsonValue &invalid :
         { QJsonValue(23), QJsonValue(49), QJsonValue(27.5), QJsonValue(true), QJsonValue("40"),
           QJsonValue(QJsonValue::Null) }) {
        const auto loaded = fromJson(
                qt::object({ { "header_size", "medium" }, { "header_font_size", invalid } }),
                standard);
        require(loaded.headerSize == mediumSize,
                "Invalid numeric size replaced the valid legacy size");
    }
    const auto disabled = fromJson(
            qt::object({ { "footer_size", "off" }, { "footer_font_size", 39 } }), standard);
    require(!disabled.footerEnabled && disabled.footerSize == 39,
            "Off discarded the remembered numeric size");

    // A strip with nothing in it takes no space, even when its size is set.
    auto empty = standard;
    empty.slotFields[3] = empty.slotFields[4] = empty.slotFields[5] = Field::Nothing;
    require(empty.header() && !empty.footer(), "An empty footer kept its strip");
    empty.headerEnabled = false;
    require(!empty.header(), "Off kept the header");

    // The preset is chosen per book; Custom is one layout for every book.
    const auto custom = toJson(edited);
    auto selection = select(qt::object({ { presetKey, "alternative_b" }, { customKey, custom } }));
    require(selection.preset == Preset::AlternativeB && selection.layout == b,
            "A saved preset was not used");
    selection = select(qt::object({ { presetKey, "custom" }, { customKey, custom } }));
    require(selection.preset == Preset::Custom && selection.layout == edited,
            "Custom did not use the saved layout");
    selection = select(qt::object({ { presetKey, "custom" } }));
    require(selection.preset == Preset::Custom && selection.layout == standard,
            "Custom without a saved layout did not start from Default");

    // Books from before presets keep their old header and footer.
    selection = select({});
    require(selection.preset == Preset::Default && selection.layout == standard,
            "Old default settings did not select Default");
    selection = select(qt::object({ { presetKey, "default" } }));
    require(selection.layout == standard, "An explicit Default did not use the new layout");
    selection = select(qt::object(
            { { "show_header", true }, { "show_footer", true }, { "show_progress_bar", true } }));
    require(selection.preset == Preset::Default && selection.layout == standard,
            "Old default flags prevented the new Default from applying");
    const auto legacySmall = qt::object({ { "header_text_size", "small" } });
    for (const auto &preferences : { legacySmall, appearance::cleanPreferences(legacySmall) }) {
        selection = select(preferences);
        require(selection.preset == Preset::Default && selection.layout.headerSize == smallSize
                        && selection.layout.footerSize == mediumSize,
                "The new default replaced an explicitly saved legacy Small size");
    }
    selection = select(qt::object({ { "show_clock", false }, { "footer_text_size", "large" } }));
    require(selection.preset == Preset::Custom && selection.layout.slotFields[0] == Field::Nothing
                    && selection.layout.slotFields[1] == Field::Chapter
                    && selection.layout.footerSize == largeSize,
            "Old custom settings were not kept as Custom");
    selection = select(qt::object({ { "show_header", false },
                                    { "show_footer", false },
                                    { "show_progress_bar", false } }));
    require(selection.layout.slotFields[0] == Field::Time
                    && selection.layout.slotFields[1] == Field::Nothing
                    && selection.layout.headerSize == smallSize && !selection.layout.footerEnabled
                    && !selection.layout.progressBar,
            "The old clock without a header was lost");
    selection = select(qt::object({ { "show_header", false }, { "show_clock", false } }));
    require(!selection.layout.header(), "An old hidden header and clock came back");
    selection = select(qt::object({ { "show_clock", false }, { customKey, custom } }));
    require(selection.preset == Preset::Custom && selection.layout == edited,
            "An old custom book replaced the saved custom layout");

    // Text preferences apply to every preset without changing its slots or progress bar.
    auto enlarged = standard;
    enlarged.headerSize = maximumSize;
    enlarged.footerSize = 37;
    enlarged.stripPadding = maximumExtraHeight;
    require(fromJson(toJson(enlarged), standard) == enlarged, "Strip heights did not round-trip");
    enlarged.headerEnabled = false;
    for (const auto chosen : presets) {
        const auto preferences = qt::object({ { presetKey, presetValue(chosen) },
                                              { customKey, custom },
                                              { textKey, textSettings(enlarged) } });
        const auto resolved = select(preferences);
        const auto expected = chosen == Preset::Custom ? edited : presetLayout(chosen);
        require(resolved.preset == chosen && resolved.layout.slotFields == expected.slotFields
                        && resolved.layout.progressBar == expected.progressBar
                        && resolved.layout.stripPadding == maximumExtraHeight
                        && resolved.layout.headerSize == maximumSize
                        && resolved.layout.footerSize == 37 && !resolved.layout.headerEnabled
                        && resolved.layout.footerEnabled,
                "Independent sizes changed the preset or were reset by it");
    }
    const auto invalidText = select(qt::object(
            { { presetKey, "custom" },
              { customKey, custom },
              { textKey,
                qt::object({ { "header_font_size", 999 }, { "footer_font_size", "40" } }) } }));
    require(invalidText.layout == edited, "Invalid text overrides did not retain legacy sizes");

    Values values;
    values.title = QStringLiteral("Alice");
    values.author = QStringLiteral("Lewis Carroll");
    values.chapter = QStringLiteral("Down the Rabbit-Hole");
    values.time = QStringLiteral("9:00");
    values.chapterPage = 6;
    values.chapterPages = 20;
    values.page = 6;
    values.pages = 193;
    require(content(standard.slotFields[1], values, standard.uppercase[1]).text
                    == values.chapter.toUpper(),
            "Default did not uppercase the chapter title");
    require(content(standard.slotFields[3], values, false).text.startsWith(QStringLiteral("15 "))
                    && content(standard.slotFields[5], values, false).text
                            == strings::percentage(3),
            "Default footer did not combine chapter pages left with whole-book percentage");
    values.battery = 80;
    const auto emberProgress = content(b.slotFields[5], values, false).text;
    require(emberProgress == strings::percentage(3), "Ember does not show whole-book progress");
    auto nextChapter = values;
    nextChapter.chapterPage = 1;
    nextChapter.chapterPages = 4;
    require(content(b.slotFields[5], nextChapter, false).text == emberProgress,
            "Ember progress resets at a chapter boundary");
    const auto chapterPage = strings::get("common.page_fraction").arg(6).arg(20);
    require(content(Field::ChapterPage, values, false).text == chapterPage,
            "Page in chapter is wrong");
    // Beside a name the page reads "6 of 20"; alone it keeps the slash.
    require(content(Field::ChapterAndPage, values, false).text
                    == strings::get("reader.chapter_position")
                               .arg(values.chapter,
                                    strings::get("header_footer.page_of").arg(6).arg(20)),
            "Chapter and page is wrong");
    const auto combined = content(Field::ChapterAndPage, values, true);
    require(combined.name == values.chapter.toUpper()
                    && combined.position
                            == strings::get("header_footer.page_of").arg(6).arg(20).toUpper(),
            "Combined chapter parts lost their case or page count");
    auto missingChapter = values;
    missingChapter.chapter.clear();
    require(content(Field::ChapterAndPage, missingChapter, false).text
                    == strings::get("header_footer.page_of").arg(6).arg(20),
            "An empty chapter left a separator before its page count");
    // An estimated total shows with a mark; a counted one is plain.
    auto estimated = values;
    estimated.pagesEstimated = estimated.chapterPagesEstimated = true;
    require(content(Field::ChapterPage, estimated, false).text
                            == strings::get("common.page_fraction")
                                       .arg(6)
                                       .arg(strings::get("common.estimated_total").arg(20))
                    && content(Field::BookPage, estimated, false).text
                            == strings::get("common.page_fraction")
                                       .arg(values.page)
                                       .arg(strings::get("common.estimated_total").arg(193))
                    && content(Field::BookPagesLeft, estimated, false).text
                            == strings::get("header_footer.pages_left")
                                       .arg(strings::get("common.estimated_total").arg(188),
                                            strings::get("stats.pages_left"))
                    && content(Field::ChapterAndPage, missingChapter, false).text
                            == strings::get("header_footer.page_of").arg(6).arg(20),
            "An estimated total needs its mark");
    estimated.chapter.clear();
    // Before the estimate there are no page numbers. The page fields say so
    // and show no percentage in their place; the percentage fields keep theirs.
    auto noPages = values;
    noPages.page = noPages.pages = noPages.chapterPage = noPages.chapterPages = 0;
    noPages.percentTenths = 427;
    noPages.chapterPercentTenths = 309;
    const auto calculating = strings::get("header_footer.calculating");
    for (const auto field :
         { Field::ChapterPage, Field::BookPage, Field::ChapterPagesLeft, Field::BookPagesLeft })
        require(content(field, noPages, false).text == calculating,
                "A page field without page numbers must show that they are being calculated");
    require(content(Field::BookPercent, noPages, false).text == QStringLiteral("42%")
                    && content(Field::ChapterPercent, noPages, false).text == QStringLiteral("30%"),
            "The percentage fields keep their percentage");
    auto printed = noPages;
    printed.useScreens = true;
    printed.printedPage = "xiv";
    require(content(Field::BookPage, printed, true).text == "xiv"
                    && content(Field::TitleAndPage, printed, true).text.endsWith("xiv")
                    && content(Field::ChapterPage, printed, false).text == calculating
                    && content(Field::BookPercent, printed, false).text == "42%",
            "Publisher labels must keep their case and leave layout progress alone");
    printed.pages = 193;
    printed.page = 6;
    printed.percentTenths = -1;
    require(content(Field::TitleAndPage, printed, true).compactPosition.isEmpty()
                    && content(Field::BookPage, printed, true).compactPosition.isEmpty(),
            "A compact layout count must not replace a printed page label");
    auto screens = values;
    screens.useScreens = true;
    require(content(Field::TitleAndPage, screens, true).compactPosition == "SCREEN 6/193"
                    && content(Field::ChapterPage, screens, true).compactPosition == "6/20"
                    && content(Field::BookPage, noPages, false).compactPosition.isEmpty(),
            "Compact counts must respect screen units and pending totals");
    require(content(Field::ChapterPage, screens, false).text == chapterPage
                    && content(Field::ChapterAndPage, screens, true).position == combined.position,
            "Chapter progress in the reading strips should omit the screen prefix");
    screens.chapterPage = 13;
    require(content(Field::ChapterPagesLeft, screens, false).text
                            == strings::get("header_footer.pages_left")
                                       .arg(8)
                                       .arg(strings::get("stats.screens_left"))
                    && content(Field::BookPage, screens, false).text
                            == strings::get("reader.screen_number")
                                       .arg(strings::get("common.page_fraction").arg(6).arg(193)),
            "Layout counts should use screens when publisher pages are enabled");
    screens.chapterPage = screens.chapterPages;
    screens.page = screens.pages;
    require(content(Field::ChapterPagesLeft, screens, false).text
                    == strings::get("header_footer.pages_left")
                               .arg(1)
                               .arg(strings::get("stats.screen_left")),
            "Use the singular for the final screen");
    require(content(Field::BookPagesLeft, screens, false).text
                            == strings::get("header_footer.pages_left")
                                       .arg(1)
                                       .arg(strings::get("stats.screen_left"))
                    && fieldLabel(Field::BookPagesLeft, true)
                            == strings::get("header_footer.field.book_screens_left"),
            "Book counts use screens with publisher page numbers");
    noPages.decimalPercentages = true;
    require(content(Field::BookPercent, noPages, false).text == QStringLiteral("42.7%")
                    && content(Field::ChapterPercent, noPages, false).text
                            == QStringLiteral("30.9%"),
            "Chapter mode lost decimal precision before estimates arrived");
    QLocale::setDefault(QLocale(QStringLiteral("it_IT")));
    // One rule for numbers: the English interface formats them the same on
    // every device, whatever its locale.
    require(content(Field::BookPercent, noPages, false).text == QStringLiteral("42.7%")
                    && content(Field::ChapterPercent, noPages, false).text
                            == QStringLiteral("30.9%"),
            "The device locale changed the decimal separator of progress");
    QLocale::setDefault(QLocale(QStringLiteral("fr_FR")));
    require(content(Field::BookPercent, noPages, false).text == QStringLiteral("42.7%"),
            "The device locale added a space before the percent sign");
    require(fieldDescription(Field::BatteryWarning)
                    == strings::get("header_footer.field_description.battery_warning")
                               .arg(QStringLiteral("%1%").arg(batteryWarningBelow)),
            "A composed label must keep the interface's percent format");
    strings::showKeys(true);
    require(content(Field::BookPercent, noPages, false).text
                    == QStringLiteral("common.percent [42.7]"),
            "Percentage formatting must keep the string key and its numeric argument");
    strings::showKeys(false);
    for (const auto *locale : { "tr_TR", "ar_EG" }) {
        QLocale::setDefault(QLocale(QString::fromLatin1(locale)));
        require(content(Field::BookPercent, noPages, false).text == QStringLiteral("42.7%"),
                "The device locale changed the order, digits or sign of progress");
    }
    QLocale::setDefault(QLocale::c());
    require(content(Field::ChapterAndPage, estimated, false).text
                    == strings::get("header_footer.page_of")
                               .arg(6)
                               .arg(strings::get("common.estimated_total").arg(20)),
            "An estimated total beside a name needs its mark");
    auto missingTotal = values;
    missingTotal.chapterPages = 0;
    require(content(Field::ChapterAndPage, missingTotal, false).position.isEmpty()
                    && content(Field::ChapterAndPage, missingTotal, false).text == values.chapter,
            "An unknown chapter total left a page suffix");
    require(content(Field::TitleAndPage, values, false).text
                    == strings::get("reader.chapter_position")
                               .arg(values.title,
                                    strings::get("header_footer.page_of").arg(6).arg(193)),
            "Title and page is wrong");
    const auto titled = content(Field::TitleAndPage, values, false);
    require(titled.name == values.title
                    && titled.position == strings::get("header_footer.page_of").arg(6).arg(193),
            "Title and page lost its parts, so a long title hides the page count");
    // The count is embedded from left to right beside a right-to-left name.
    auto arabic = values;
    arabic.title = arabic.chapter = QString::fromUtf8("ألف ليلة وليلة");
    for (const auto field : { Field::TitleAndPage, Field::ChapterAndPage }) {
        const auto position = content(field, arabic, false).position;
        require(position.startsWith(QChar(0x202A)) && position.endsWith(QChar(0x202C)),
                "A page count beside an Arabic name is out of order");
    }
    require(pageCount(Field::ChapterPage) && pageCount(Field::BookPage)
                    && !pageCount(Field::ChapterAndPage),
            "Only lone page counts keep half spaces");
    require(content(Field::Chapter, values, true).text == QStringLiteral("DOWN THE RABBIT-HOLE"),
            "Uppercase did not apply");
    require(content(Field::ChapterPagesLeft, values, false).text.startsWith(QStringLiteral("15 ")),
            "Pages left counts the current page");
    auto lastPage = values;
    lastPage.chapterPage = lastPage.chapterPages;
    lastPage.page = lastPage.pages;
    require(content(Field::ChapterPagesLeft, lastPage, false).text
                    == strings::get("header_footer.pages_left")
                               .arg(1)
                               .arg(strings::get("stats.page_left")),
            "The last page of a chapter shows 1 page left");
    require(content(Field::BookPagesLeft, values, false).text
                            == strings::get("header_footer.pages_left")
                                       .arg(188)
                                       .arg(strings::get("stats.pages_left"))
                    && content(Field::BookPagesLeft, lastPage, false).text
                            == strings::get("header_footer.pages_left")
                                       .arg(1)
                                       .arg(strings::get("stats.page_left"))
                    && content(Field::BookPagesLeft, {}, false).empty()
                    && fieldLabel(Field::BookPagesLeft)
                            == strings::get("header_footer.field.book_pages_left"),
            "Book pages left includes the current page and needs a book total");
    auto matter = values;
    matter.page = 0;
    require(content(Field::BookPagesLeft, matter, false).text
                    == strings::get("header_footer.pages_left")
                               .arg(193)
                               .arg(strings::get("stats.pages_left")),
            "Front matter should leave the whole main-text count");
    matter.page = matter.pages + 1;
    require(content(Field::BookPagesLeft, matter, false).text
                    == strings::get("header_footer.pages_left")
                               .arg(0)
                               .arg(strings::get("stats.pages_left")),
            "Back matter should leave zero main-text pages");
    const auto chapterPagesLeft = std::find(std::begin(choosableFields), std::end(choosableFields),
                                            Field::ChapterPagesLeft);
    require(chapterPagesLeft < std::end(choosableFields) - 1
                    && chapterPagesLeft[1] == Field::BookPagesLeft,
            "Book pages left should follow chapter pages left in the picker");
    auto bookPagesLeft = standard;
    bookPagesLeft.slotFields[3] = Field::BookPagesLeft;
    const auto bookPagesLeftJson = toJson(bookPagesLeft);
    require(bookPagesLeftJson.value("bottom_left").toString() == "book_pages_left"
                    && fromJson(bookPagesLeftJson, standard) == bookPagesLeft,
            "A layout with book pages left did not round-trip");
    const auto battery = content(Field::Battery, values, false);
    require(battery.batteryIcon && battery.text.isEmpty() && battery.battery == 80,
            "Battery is not an icon");
    require(content(Field::BatteryPercent, values, false).text == strings::percentage(80),
            "Battery percentage is missing");
    require(content(Field::BatteryPercent, values, false).batteryIcon,
            "Battery with percentage lost its icon");
    for (const bool charging : { false, true }) {
        auto status = values;
        status.charging = charging;
        for (const int percent : { -1, 0, 1, 80, 100 }) {
            status.battery = percent;
            const auto shown = content(Field::BatteryPercentOnly, status, false);
            require(!shown.batteryIcon
                            && shown.text
                                    == (percent < 0 ? QString() : strings::percentage(percent)),
                    "Percentage-only battery showed an icon or the wrong text");
        }
        status.deviceStatus = false;
        require(content(Field::BatteryPercentOnly, status, false).empty(),
                "Percentage-only battery showed without device status");
    }
    edited.slotFields[5] = Field::BatteryPercentOnly;
    require(toJson(edited).value("bottom_right").toString()
                            == QStringLiteral("battery_percent_only")
                    && fromJson(toJson(edited), standard) == edited,
            "Percentage-only battery layout did not round-trip");
    require(field(QStringLiteral("battery_percent")) == Field::BatteryPercent,
            "The existing battery percentage choice changed");
    // Nickel's count: the page on screen is read and the result rounds down,
    // so page 6 of 20 is 30% and the last page is 100%.
    require(content(Field::ChapterPercent, values, false).text == strings::percentage(30),
            "Percent of chapter is wrong");
    require(content(Field::BookPercent, values, false).text == strings::percentage(3),
            "Percent of book is wrong");
    {
        auto last = values;
        last.page = last.pages;
        require(content(Field::BookPercent, last, false).text == strings::percentage(100),
                "The last page is not 100%");
    }
    {
        auto decimal = values;
        decimal.decimalPercentages = true;
        decimal.pages = 1000;
        decimal.chapterPages = 1000;
        for (const int page : { 0, 1, 80, 81, 999, 1000, 1001 }) {
            decimal.page = decimal.chapterPage = page;
            const int tenths = qBound(1, page, 1000);
            const auto expected = QString("%1.%2%").arg(tenths / 10).arg(tenths % 10);
            require(content(Field::BookPercent, decimal, false).text == expected
                            && content(Field::ChapterPercent, decimal, true).text == expected,
                    "Decimal progress lost a small session or a page boundary");
        }
        for (const int pages : { 1, 3, 83, 1000000, 2147483647 }) {
            decimal.pages = pages;
            decimal.page = pages;
            require(content(Field::BookPercent, decimal, false).text == "100.0%",
                    "Decimal progress lost the last page");
            if (pages > 1) {
                --decimal.page;
                require(content(Field::BookPercent, decimal, false).text != "100.0%",
                        "Decimal progress rounded up before the last page");
            }
        }
        decimal.pages = 83;
        decimal.page = 1;
        require(content(Field::BookPercent, decimal, false).text == "1.2%",
                "Decimal progress changed the current-page accounting");
        decimal.page = 82;
        require(content(Field::BookPercent, decimal, false).text == "98.7%",
                "Decimal progress did not round down");
        decimal = values;
        decimal.decimalPercentages = true;
        for (const auto field : fields)
            if (field != Field::BookPercent && field != Field::ChapterPercent)
                require(content(field, decimal, false) == content(field, values, false),
                        "Progress precision changed a battery, time or combined page field");
        decimal.pages = decimal.chapterPages = 0;
        require(content(Field::BookPercent, decimal, false).empty()
                        && content(Field::ChapterPercent, decimal, false).empty(),
                "Unknown lengths showed decimal progress");
    }
    // Battery warning shows the battery only below its threshold.
    require(content(Field::BatteryWarning, values, false).empty(), "Battery warning showed at 80%");
    {
        auto low = values;
        low.battery = batteryWarningBelow - 1;
        const auto warning = content(Field::BatteryWarning, low, false);
        require(warning.batteryIcon && warning.text == strings::percentage(batteryWarningBelow - 1),
                "Battery warning did not show a low battery");
        low.battery = batteryWarningBelow;
        require(content(Field::BatteryWarning, low, false).empty(),
                "Battery warning showed at the threshold");
    }
    // Only the fields whose names do not explain them carry a description.
    for (const auto field : fields)
        require(fieldDescription(field).isEmpty()
                        == (field != Field::BatteryWarning && field != Field::ChapterTimeLeft
                            && field != Field::BookTimeLeft && field != Field::BookStatus),
                "A field has the wrong description");
    // Every field is offered, each once.
    for (const auto field : fields)
        require(std::count(std::begin(choosableFields), std::end(choosableFields), field) == 1,
                "A field is not offered exactly once");
    require(content(Field::ChapterTimeLeft, values, false).empty(),
            "Time left showed without a chapter length");
    values.learningPace = true;
    require(content(Field::ChapterTimeLeft, values, false).text
                            == strings::get("header_footer.learning_pace")
                    && content(Field::BookTimeLeft, values, false).text
                            == strings::get("header_footer.learning_pace"),
            "Time left did not say the pace is still being learned");
    values.learningPace = false;
    values.chapterMilliseconds = 18 * 60000;
    values.bookMilliseconds = 4 * 3600000 + 5 * 60000;
    require(content(Field::ChapterTimeLeft, values, false).text
                    == strings::get("header_footer.time_left")
                               .arg(strings::get("stats.duration_minutes").arg(18)),
            "Time left in chapter is wrong");
    require(content(Field::BookTimeLeft, values, false).text
                    == strings::get("header_footer.time_left")
                               .arg(strings::get("stats.duration_hours").arg(4).arg(5)),
            "Time left in book is wrong");
    values.learningPace = true;
    require(content(Field::BookTimeLeft, values, false).text.startsWith(QStringLiteral("≈ ")),
            "A rough estimate was shown as a learned pace");
    values.approximateTime = true;

    values.bookMilliseconds = 12 * 60000;
    require(content(Field::ChapterTimeLeft, values, false).text == QStringLiteral("≈ 18 min left")
                    && content(Field::BookTimeLeft, values, false).text
                            == QStringLiteral("≈ 12 min left"),
            "Minute estimates lost the learning marker");
    values.learningPace = false;
    for (int minute = 15; minute > 0; --minute) {
        values.chapterMilliseconds = minute * 60000;
        require(content(Field::ChapterTimeLeft, values, false).text
                        == QString("%1 min left").arg(minute),
                "Approximate chapter time did not count down by the minute");
    }
    values.chapterMilliseconds = 78 * 60000;
    require(content(Field::ChapterTimeLeft, values, false).text == "1 h 18 min left",
            "A long chapter was rounded to a quarter hour");

    struct Estimate
    {
        qint64 milliseconds;
        QString duration;
    };

    const Estimate estimates[] = {
        { 1, "1 min" },
        { 90000, "2 min" },
        { 15 * 60000 - 1, "15 min" },
        { 15 * 60000, "about 15 minutes" },
        { 22 * 60000 + 29999, "about 15 minutes" },
        { 22 * 60000 + 30000, "about 30 minutes" },
        { 52 * 60000, "about 45 minutes" },
        { 52 * 60000 + 30000, "about an hour" },
        { 61 * 60000, "about an hour" },
        { 78 * 60000, "about 1 h 15 min" },
        { 120 * 60000, "about 2 hours" },
        { 263 * 60000, "about 4 h 30 min" },
    };
    for (const auto &estimate : estimates) {
        values.learningPace = estimate.milliseconds >= 15 * 60000;
        values.bookMilliseconds = estimate.milliseconds;
        const auto expected = strings::get("header_footer.time_left").arg(estimate.duration);
        require(content(Field::BookTimeLeft, values, false).text == expected,
                "Approximate book time crossed a rounding boundary incorrectly");
        require(content(Field::BookTimeLeft, values, true).text == expected.toUpper(),
                "Approximate time ignored uppercase or added a second learning marker");
    }
    require(!remainingTime::approximateBookDuration(std::numeric_limits<qint64>::max()).isEmpty(),
            "A large estimate overflowed approximate formatting");
    values.learningPace = true;
    values.chapterMilliseconds = values.bookMilliseconds = -1;
    require(content(Field::BookTimeLeft, values, false).text
                    == strings::get("header_footer.learning_pace"),
            "Approximate mode lost the unknown-pace message");
    values.learningPace = false;
    require(content(Field::BookTimeLeft, values, false).empty(),
            "Unknown approximate time became a numeric estimate");
    values.chapterMilliseconds = values.bookMilliseconds = 0;
    require(content(Field::ChapterTimeLeft, values, false).empty(),
            "A zero approximate estimate displayed time left");
    values.approximateTime = false;
    values.deviceStatus = false;
    require(content(Field::Battery, values, false).empty(),
            "The battery showed on a host without device status");
    require(content(Field::Time, values, false).text == values.time,
            "The time hid with device status");
    // The performance times show milliseconds, or nothing while unknown.
    require(content(Field::PageTurnTime, values, false).empty()
                    && content(Field::ChapterLoadTime, values, false).empty(),
            "An unknown time showed a value");
    values.pageTurnMilliseconds = 12;
    values.chapterLoadMilliseconds = 0;
    require(content(Field::PageTurnTime, values, false).text == QStringLiteral("12 ms")
                    && content(Field::ChapterLoadTime, values, false).text
                            == QStringLiteral("0 ms"),
            "A performance time is wrong");
    require(std::end(choosableFields)[-3] == Field::PageTurnTime
                    && std::end(choosableFields)[-2] == Field::ChapterLoadTime
                    && std::end(choosableFields)[-1] == Field::BookStatus,
            "The debug fields are not together at the end of the list");
    // Book status: the last turn time, then fast with the layout's progress
    // or failure, or full with the time the whole book took when it is known.
    Values status;
    require(content(Field::BookStatus, status, false).text == QStringLiteral("layout: fast"),
            "Book status without a turn or progress is wrong");
    status.wholeBookPercent = 37;
    require(content(Field::BookStatus, status, false).text == QStringLiteral("layout: fast (37%)"),
            "Book status does not show the layout's progress");
    status.pageTurnMilliseconds = 22;
    require(content(Field::BookStatus, status, false).text
                    == QStringLiteral("turn: 22ms | layout: fast (37%)"),
            "Book status does not lead with the turn time");
    require(content(Field::BookStatus, status, true).text
                    == QStringLiteral("TURN: 22MS | LAYOUT: FAST (37%)"),
            "Book status does not follow the slot's capitals");
    status.wholeBookFailed = true;
    require(content(Field::BookStatus, status, false).text
                    == QStringLiteral("turn: 22ms | layout: fast (failed)"),
            "Book status does not show a failed build");
    status = {};
    status.wholeBook = true;
    require(content(Field::BookStatus, status, false).text == QStringLiteral("layout: full"),
            "Book status of a whole book is not full");
    status.wholeBookMilliseconds = 9249;
    require(content(Field::BookStatus, status, false).text == QStringLiteral("layout: full (9.2s)"),
            "Book status does not show a short whole-book time with a decimal");
    status.wholeBookMilliseconds = 55400;
    require(content(Field::BookStatus, status, false).text == QStringLiteral("layout: full (55s)"),
            "Book status does not show a long whole-book time in whole seconds");
    require(!fieldDescription(Field::BookStatus).isEmpty()
                    && field("book_status") == Field::BookStatus,
            "Book status has no description or saved name");
    auto timed = standard;
    timed.slotFields[2] = Field::PageTurnTime;
    timed.slotFields[4] = Field::ChapterLoadTime;
    const auto timedJson = toJson(timed);
    require(timedJson.value("top_right").toString() == QStringLiteral("page_turn_time")
                    && timedJson.value("bottom_center").toString()
                            == QStringLiteral("chapter_load_time")
                    && fromJson(timedJson, standard) == timed,
            "A layout with performance times did not round-trip");
    // A build that does not know a field name leaves only that slot empty
    // and keeps the rest of the layout. An older build reads this build's
    // new names the same way.
    auto unknown = timedJson;
    unknown["top_right"] = QStringLiteral("a_later_field");
    auto expected = timed;
    expected.slotFields[2] = Field::Nothing;
    require(fromJson(unknown, standard) == expected,
            "An unknown field name changed more than its own slot");
    // A layout saved before the performance times loads as it was.
    const auto old = qt::object({ { "top_left", "time" },
                                  { "top_center", "chapter" },
                                  { "top_right", "nothing" },
                                  { "bottom_left", "chapter_pages_left" },
                                  { "bottom_center", "nothing" },
                                  { "bottom_right", "book_percent" },
                                  { "header_size", "small" },
                                  { "footer_size", "small" },
                                  { "uppercase", false },
                                  { "progress_bar", false } });
    auto oldLayout = standard;
    oldLayout.headerSize = oldLayout.footerSize = smallSize;
    oldLayout.uppercase.fill(false);
    require(fromJson(old, standard) == oldLayout, "An old layout changed on load");
    // The bar position is optional: missing or unknown keeps the fallback,
    // and a saved layout keeps the position it had.
    require(!fromJson(old, standard).progressBarTop, "A layout without a position moved the bar");
    auto topBar = standard;
    topBar.progressBar = topBar.progressBarTop = true;
    require(toJson(topBar).value("progress_bar_position").toString() == "top",
            "A top bar was not saved as top");
    require(fromJson(toJson(topBar), standard) == topBar, "A top bar did not load back");
    auto unknownPosition = toJson(topBar);
    unknownPosition["progress_bar_position"] = "left";
    require(fromJson(unknownPosition, standard).progressBarTop == standard.progressBarTop,
            "An unknown bar position was used");
    require(progressEdge(topBar) == BarEdge::Top && progressEdge(standard) == BarEdge::None,
            "The bar edge does not follow the layout");
    // Ticks are optional too: a layout without them draws none.
    require(!fromJson(old, standard).progressTicks, "A layout without ticks gained them");
    auto ticked = topBar;
    ticked.progressTicks = true;
    require(fromJson(toJson(ticked), standard) == ticked, "Ticks did not load back");
    for (int slot = 0; slot < slotCount; ++slot)
        require(!slotLabel(slot).isEmpty(), "A slot has no name");
    for (const auto field : fields)
        require(!fieldLabel(field).startsWith(QStringLiteral("header_footer.")),
                "A field has no label");
    for (const auto value : presets)
        require(!presetLabel(value).startsWith(QStringLiteral("header_footer.")),
                "A preset has no label");
    return 0;
}
