#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::pinnedBookmarks_data()
{
    screenshotVariants();
}

void ScreenshotTests::pinnedBookmarks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPinnedBookmarks(preset, dark);
}

void ScreenshotTests::percentageFormat_data()
{
    screenshotVariants();
}

void ScreenshotTests::percentageFormat()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPercentageFormat(preset, dark, true);
}

void ScreenshotTests::headerFooterSizes_data()
{
    screenshotVariants();
}

void ScreenshotTests::headerFooterSizes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkHeaderFooterSizes(preset, dark);
}

void ScreenshotTests::menuBookProgress_data()
{
    screenshotVariants();
}

void ScreenshotTests::menuBookProgress()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkMenuBookProgress(preset, dark);
}
