#pragma once
#include "model/header_footer_content.h"
#include "settings/header_footer_layout.h"

namespace kobalt::headerfooter {
// The text of a page total. An estimated one shows with a mark, such as
// ~300.
QString pageTotal(int pages, bool estimated);

// What the reader knows about the book and the device. Pages count from 1.
// A negative estimate has no time to show. `learningPace` marks an estimate
// that still needs reading history, or the native fallback's learning delay.
struct Values
{
    QString title, author, chapter, time;
    QString matterPage, printedPage;
    bool useScreens = false;
    int chapterPage = 0, chapterPages = 0, page = 0, pages = 0;
    // True for a total that is an estimate. It shows with a mark.
    bool pagesEstimated = false, chapterPagesEstimated = false;
    // The percent of the book that is read, when the book has no page
    // numbers: the engine has the text of only a part of it. Each page
    // field then shows its percent form in the same place: the book page
    // shows "N% read", pages left in the chapter shows "N% left", and a
    // page beside a name shows a percent. Negative when the page numbers
    // are known. chapterPercentTenths is the same for the chapter, or
    // negative when it is not known.
    int percentTenths = -1, chapterPercentTenths = -1;
    bool chapterPagesPending = false;
    int battery = -1;
    bool charging = false;
    // False on hosts that hide device status, such as the desktop app. It
    // hides the battery; the time still shows.
    bool deviceStatus = true;
    qint64 chapterMilliseconds = -1, bookMilliseconds = -1;
    bool learningPace = false;
    bool approximateTime = false;
    bool decimalPercentages = false;
    // How long the last page turn took, from the accepted tap to the new
    // page image, and how long the engine took to load the last chapter or
    // part of a chapter. Negative when not known: before the first turn, and
    // for the chapter load when the engine has the whole book.
    qint64 pageTurnMilliseconds = -1, chapterLoadMilliseconds = -1;
    // The Book status field: whether the whole book is laid out, how far
    // its build is in percent (-1 when none runs), how long the whole book
    // took from the opening or the last new layout (-1 when not known), and
    // whether its build failed.
    bool wholeBook = false;
    int wholeBookPercent = -1;
    qint64 wholeBookMilliseconds = -1;
    bool wholeBookFailed = false;
};

Content content(Field field, const Values &values, bool uppercase);
// A page count alone, such as 5 / 33, which is drawn with half-width spaces.
bool pageCount(Field field);

QString fieldLabel(Field field, bool useScreens = false);
// A line that explains a field whose name does not, or an empty string.
QString fieldDescription(Field field);
QString slotLabel(int slot);
QString presetLabel(Preset preset);
} // namespace kobalt::headerfooter
