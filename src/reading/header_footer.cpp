#include "header_footer.h"
#include "remaining_time.h"
#include "reading_progress.h"
#include "support/percentage_text.h"
#include <algorithm>

namespace kobalt::headerfooter {
QString pageTotal(int pages, bool estimated)
{
    return estimated ? strings::get("common.estimated_total").arg(pages) : QString::number(pages);
}

namespace {
QString pageFraction(int page, int pages, bool estimated, bool useScreens)
{
    return pages > 0 ? screenLabel(strings::get("common.page_fraction")
                                           .arg(page)
                                           .arg(pageTotal(pages, estimated)),
                                   useScreens)
                     : QString();
}

// A local estimate remains approximate while reading history accumulates.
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

// Keeps a page count in its own order beside an Arabic or Hebrew name.
QString besideName(const QString &name, const QString &position)
{
    const bool rightToLeft = std::any_of(name.cbegin(), name.cend(), [](QChar ch) {
        return ch.direction() == QChar::DirR || ch.direction() == QChar::DirAL;
    });
    if (!rightToLeft || position.isEmpty())
        return position;
    // Qt 5.2 has no isolates, so this embeds the count from left to right.
    return QChar(0x202A) + position + QChar(0x202C);
}

QString joined(const QString &name, const QString &position)
{
    if (name.isEmpty() || position.isEmpty())
        return name.isEmpty() ? position : name;
    return strings::get("reader.chapter_position").arg(name, position);
}
} // namespace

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
        // Chapter counts always follow the layout, so both chapter fields omit the unit.
        result.text = values.percentTenths >= 0 || values.chapterPagesPending
                ? calculating()
                : pageFraction(values.chapterPage, values.chapterPages,
                               values.chapterPagesEstimated, false);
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
        result.name = values.chapter;
        result.position = besideName(values.chapter,
                                     values.percentTenths >= 0 || values.chapterPagesPending
                                             ? calculating()
                                             : pageOf(values.chapterPage, values.chapterPages,
                                                      values.chapterPagesEstimated, false));
        result.text = joined(result.name, result.position);
        break;
    case Field::TitleAndPage:
        result.name = values.title;
        result.position = besideName(values.title,
                                     values.percentTenths >= 0
                                             ? calculating()
                                             : pageOf(values.page, values.pages,
                                                      values.pagesEstimated, values.useScreens));
        result.text = joined(result.name, result.position);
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
        if (field == Field::BookPage) {
            result.text = label;
            return result;
        }
        // A printed page label keeps its own case.
        result.name = uppercase ? values.title.toUpper() : values.title;
        result.position = besideName(values.title, label);
        result.text = joined(result.name, result.position);
        return result;
    }
    if (uppercase) {
        result.text = result.text.toUpper();
        result.name = result.name.toUpper();
        result.position = result.position.toUpper();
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
