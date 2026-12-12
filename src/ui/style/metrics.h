#pragma once
#include <QMargins>
#include <QRect>
#include <QSize>
#include <QString>
#include <QtGlobal>
#include "scale.h"

namespace kobalt::ui::metrics {
// Sizes are pixels on a 300 ppi screen and scale to the device's density; see
// scale.h. Counts and times stay plain numbers. Keep these
// independent of Qt version and firmware. Icon paths use their own fixed
// drawing coordinates; book typography and refresh rectangles are not UI metrics.
namespace lightSwipe {
inline constexpr Px width{ 580 }, height{ 252 }, inset{ 64 }, iconWidth{ 140 }, iconHeight{ 156 },
        gap{ 48 };
inline constexpr Px percentText{ 78 }, captionText{ 32 }, captionGap{ 16 };
inline constexpr int hideMilliseconds = 850;
inline constexpr int finalPercentageMilliseconds = 1500;
// Wait for a pause in the swipe before changing e-ink feedback.
inline constexpr int feedbackMilliseconds = 150;
} // namespace lightSwipe

namespace spacing {
inline constexpr Px row{ 16 }, section{ 24 }, gutter{ 48 };
}

namespace text {
inline constexpr TextPx small{ 32 }, secondary{ 30 }, explanation{ 32 }, body{ 36 };
inline constexpr TextPx choice{ 36 }, heading{ 36 }, opening{ 40 }, typography{ 44 },
        pageHeading{ 48 };
} // namespace text

namespace control {
inline constexpr Px border{ 2 }; // Two pixels at 300 ppi, one at the Nia's 212 ppi.
inline constexpr Px minimumHeight{ 60 }, padding{ 4 };
inline constexpr TextPx captionValueText{ 24 };
inline constexpr Px captionWidth{ 280 }, captionGap{ 8 }, captionRight{ 12 };
inline constexpr Px rowGap{ 16 }, sectionGap{ 8 }, itemGap{ 16 }, fontPickerGap{ 16 };
inline constexpr Px segmentHeight{ 48 }, segmentVerticalPadding{ 12 },
        segmentHorizontalPadding{ 16 };
inline constexpr Px stepSize{ 72 }, stepIconInset{ 10 };
// The band for a slider's marker labels grows with their text.
inline constexpr TextPx sliderLabelHeight{ 36 };
inline constexpr Px sliderHeight{ 72 }, sliderInset{ 25 }, sliderRadius{ 23 },
        sliderInnerRadius{ 16 };
inline constexpr Px sliderFillHeight{ 4 };
inline constexpr Px sliderMarkerTop{ 3 }, sliderMarkerHeight{ 8 }, sliderMarkerWidth{ 2 };
inline constexpr Px iconCanvas{ 64 }, actionInkSize{ 52 }, closeInkSize{ 44 }, iconSize{ 48 },
        chapterIconSize{ 44 };
inline constexpr Px iconButtonWidth{ 72 }, typographyButtonWidth{ 72 }, buttonRadius{ 0 };
inline constexpr Px toolbarButtonSize{ 68 };
inline constexpr Px elidingIconGap{ 16 };
inline constexpr Px outlinedHeight{ 54 }, outlinedVerticalPadding{ 8 },
        outlinedHorizontalPadding{ 24 };
} // namespace control

namespace panel {
inline constexpr PxMargins toolbarMargins{ 16, 12, 16, 12 },
        footerMargins{ spacing::gutter, Px{ 16 }, spacing::gutter, Px{ 16 } };
inline constexpr PxMargins margins{ 32, 32, 32, 32 }, rowsMargins{ 16, 0, 16, 0 };
inline constexpr PxMargins contentMargins{ margins.left() + rowsMargins.left(), spacing::section,
                                           margins.right() + rowsMargins.right(),
                                           spacing::section };
inline constexpr Px gap{ 8 }, toolbarGap{ 18 }, footerGap{ 18 }, toolbarHeight{ 152 },
        footerHeight{ 280 };
inline constexpr Px exitLabelExtraRight{ 6 };
inline constexpr PxMargins statusMargins{ 12, 0, 15, 0 };
// The status line's text and the boxes around it grow with large text. The
// battery's slot follows the icon scale; the battery glyph keeps its size.
inline constexpr TextPx statusHeight{ 40 }, statusText{ 30 }, sessionText{ 32 },
        batteryWidth{ 132 }, batteryText{ 24 };
inline constexpr Px statusGap{ 8 };
inline constexpr IconPx batteryIconSize{ 56 };
inline constexpr IconPx bluetoothIconSize{ 32 }, wifiIconWidth{ 40 };
inline constexpr Px bluetoothGap{ 12 };
// The battery text ends before the icon, so the inset follows the icon's size.
inline constexpr IconPx batteryTextInset{ 68 };
inline constexpr Px batteryBodyWidth{ 46 }, batteryBodyHeight{ 24 };
inline constexpr qreal batteryStroke = 1.5;

inline QRect toolbar(const QSize &size)
{
    return { 0, 0, size.width(), toolbarHeight };
}

inline QRect footer(const QSize &size)
{
    return { 0, size.height() - footerHeight, size.width(), footerHeight };
}
} // namespace panel

namespace light {
inline constexpr int pollMilliseconds = 500;
}

namespace sleep {
inline constexpr Px inset{ 48 }, bottom{ 96 }, width{ 620 }, padding{ 36 }, gap{ 20 }, lineGap{ 8 },
        border{ 2 };
inline constexpr Px titleText{ 60 }, detailText{ 32 }, batteryText{ 28 }, batteryGap{ 12 };
inline constexpr Px captionText{ 26 };
inline constexpr Px ribbonWidth{ 280 }, ribbonRight{ 104 }, ribbonTop{ 120 }, ribbonPadding{ 22 },
        ribbonNotch{ 70 };
inline constexpr Px ribbonOutline{ 4 }, ribbonPercentText{ 104 }, ribbonRule{ 70 }, ribbonGap{ 22 };
} // namespace sleep

namespace scrubber {
inline constexpr Px barHeight{ 144 }, verticalPadding{ 16 }, gap{ 20 }, captionHeight{ 68 },
        padding{ 16 }, text{ 24 };
inline constexpr Px actionHeight{ 72 }, actionTop{ 40 }, closeWidth{ 80 };
inline constexpr Px overviewHeight{ 192 }, overviewWindow{ 64 }, overviewBottomPadding{ 20 },
        rangeLabelHeight{ 28 };
inline constexpr Px overviewTrack{ 28 }, overviewGrip{ 64 }, overviewIcon{ 32 },
        overviewIconPadding{ 8 }, overviewLens{ 56 };
inline constexpr Px overviewBracketMinimum{ 10 }, overviewBracketMaximum{ 20 };
inline constexpr Px overviewDashSpacing{ 20 }, overviewDashHeight{ 10 }, overviewTickGap{ 8 },
        overviewTickHeight{ 12 };
inline constexpr qreal previewHeightFraction = .9;
inline constexpr int minimumZoomSpan = 60;
} // namespace scrubber

namespace loading {
inline constexpr Px dot{ 40 }, dotGap{ 24 }, square{ 34 }, squareGap{ 14 }, logoWidth{ 144 },
        logoHeight{ 155 };
inline constexpr int delayMilliseconds = 1000, dotMilliseconds = 300, segmentMilliseconds = 180;
} // namespace loading

namespace settings {
inline constexpr PxMargins displayMargins{ 16, 24, 16, 24 };
inline constexpr Px rowGap{ 16 };
inline constexpr int tabBorder = 1;
inline constexpr Px tabHeight{ 56 }, tabVerticalPadding{ 8 }, tabHorizontalPadding{ 24 };
inline constexpr Px optionHeight{ 116 };
inline constexpr Px checkboxSize{ 40 }, checkboxTop{ 4 }, labelLeft{ 0 }, toggleWidth{ 80 },
        toggleHeight{ 48 }, toggleGap{ 24 };
inline constexpr Px descriptionTop{ 48 }, descriptionBottom{ 16 };
// Keep supporting text clear of the row edges when it sets the row's height.
inline constexpr Px descriptionPadding{ 12 };
// The Display tab's Modes row: a cell's padding above and below its content
// and beside a neighbouring cell, its end padding after the check box, and
// the check box, a little smaller than a Settings row's.
inline constexpr Px modeCellTop{ 22 }, modeCellSide{ 24 }, modeCellEnd{ 16 };
inline constexpr Px modeCheck{ 36 };
// The widest page that shows the modes as cells; wider pages show Settings
// rows. Like every size here, it is physical: 960 is 3.2 inches. A six-inch
// page in portrait is about 880 wide beside the tab rail, and a phone's is
// narrower. A seven-inch page is about 1040 at 125% text, and landscape
// pages are wider still. 960 sits between the two.
inline constexpr Px modeCellsWidth{ 960 };
} // namespace settings

namespace about {
inline constexpr PxMargins margins{ 16, 16, 16, 16 };
inline constexpr Px logoSize{ 112 }, wordmarkText{ 72 };
inline constexpr TextPx exitText{ 40 };
inline constexpr Px gap{ 20 }, actionHeight{ 48 };
// Version, Qt build and commit form one block with tighter lines, between two rules.
inline constexpr Px buildGap{ 6 }, ruleWidth{ 420 }, sectionGap{ 16 };
inline constexpr TextPx commitText{ 26 }, buildNumberText{ 22 };
} // namespace about

namespace navigation {
inline constexpr Px headingTop{ 20 }, headingSide{ 224 }, height{ control::stepSize };
inline constexpr Px backLeft{ 16 }, backWidth{ 192 };
inline constexpr Px arrowLeft{ 8 }, arrowSize{ 48 };
inline constexpr Px labelLeft{ 64 }, labelRight{ 8 };
inline constexpr Px margin{ spacing::gutter }, compactMargin{ control::border },
        buttonWidth{ control::stepSize }, compactButtonWidth{ control::stepSize };
inline constexpr Px bottom{ 88 }, compactBottom{ 80 };
} // namespace navigation

namespace choices {
inline constexpr Px pickerHeader{ 112 }, pickerRow{ 144 };
inline constexpr Px fontArrowSize{ 40 };
inline constexpr Px fontRowHeight{ 72 };
inline constexpr Px fontButtonHeight{ 72 };
inline constexpr Px fontButtonLeft{ 24 }, fontButtonWidthReserve{ 104 }, fontArrowRight{ 38 };
inline constexpr Px sampleBase{ 34 }, sampleInkHeight{ 25 }, sampleMinimum{ 28 },
        sampleMaximum{ 48 };
} // namespace choices

namespace list {
inline constexpr Px oneLine{ 96 }, twoLines{ 146 }, threeLines{ 168 };
}

namespace chrome {
// Kobalt navigation: the header, the bottom tabs and the Settings rows.
// Full-screen views and sheets reuse these so they match the reading chrome.
// The status strip holds one line of status text and grows with it.
inline constexpr TextPx statusHeight{ 60 };
inline constexpr Px actionHeight{ 112 }, heavyRule{ 3 };
// The strip below a bar that holds a list's choices, such as the Library's
// sort and views or the Bookmarks list's sort and action.
inline constexpr Px toolStripHeight{ 100 };

inline int headerHeight()
{
    return statusHeight + actionHeight;
}

inline constexpr Px cellWidth{ 118 }, inset{ 36 };
// A header with more actions than a narrow screen holds at the usual width
// uses this cell width there. It stays above the 7.6 mm touch-target minimum.
inline constexpr Px compactCellWidth{ 96 };
inline constexpr IconPx cellIcon{ 40 }, backIcon{ 44 };
inline constexpr Px returnLabelGap{ 25 }; // 6 points at 300 ppi.
inline constexpr Px returnArrowOffset{ 2 }, returnTitleOffset{ 1 };
inline constexpr TextPx labelText{ 30 }, descriptionText{ 25 }, countText{ 28 }, tabText{ 26 },
        titleText{ about::exitText };
// A bottom tab centers its icon and label as one group.
inline constexpr IconPx tabIcon{ 48 };
inline constexpr Px tabGap{ 10 };
inline constexpr Px bottomTabHeight{ 118 }, bottomTabGap{ 13 };
inline constexpr TextPx bottomTabText{ 25 };
inline constexpr TextPx captionText{ 22 }, numberText{ 22 };
// The small label above a caption dropdown's value.
inline constexpr TextPx captionLabelText{ 17 };
// The distance between the centres of a list row's label and its note line.
// It grows with the text, so larger labels keep their gap to the note.
inline constexpr TextPx noteLinePitch{ 40 };
inline constexpr Px captionSpacing{ 2 };
inline constexpr Px themingRowHeight{ 140 };
inline constexpr Px listActionHeight{ list::twoLines }, menuActionHeight{ 128 },
        optionHeight{ list::twoLines }, checkSize{ 48 };
// Settings tabs stack an icon over a label, as the bottom tabs do. The rail
// is as wide as its widest label with this margin on each side.
inline constexpr Px railRowHeight{ 124 }, railInset{ 28 };
inline constexpr Px chevronRight{ 42 }, actionRight{ 112 }, statsTopPadding{ heavyRule };
inline constexpr TextPx queryText{ 36 };
inline constexpr Px selectorGap{ 16 }, selectorIcon{ 36 };
// A label and its description, or a caption and the text below it.
inline constexpr Px textGap{ 12 }, blockTop{ 28 };
// Zen mode's reading menu: centered groups of cells at today's six-inch tab
// width, with rounded outer corners and a rule heavier than the regular bars'.
inline constexpr Px zenCellWidth{ 214 }, zenCorner{ 28 }, zenRule{ 5 };
// The top group's cells are wider, so the reading stats below them have room.
// The stats panel holds one row of figures with their captions and grows with
// large text. The ≈ of an estimate sits between the number and unit sizes.
inline constexpr Px zenTopCellWidth{ 250 };
inline constexpr TextPx zenStatsHeight{ 150 }, zenStatText{ 46 }, zenStatUnit{ 24 },
        zenStatApproximate{ 34 };
} // namespace chrome

namespace chapters {
// Stats: the chapter row, the chart of every chapter, a row with the chapter's
// and the book's word totals, and three figure cells.
inline constexpr Px rowHeight{ 120 }, headingGap{ 4 }, chartHeight{ 248 };
inline constexpr Px growthShortEdge{ 1072 }, maximumGrowth{ 150 }, exposedPaper{ 180 };
inline constexpr Px barsTop{ 30 }, barsHeight{ 150 }, tickGap{ 4 }, tickHeight{ 8 }, tickWidth{ 2 },
        numberTop{ 14 };
// Cells have the same padding above the caption and below the detail, which
// may take two lines on narrow screens.
inline constexpr int detailLines = 2;
inline constexpr Px cellPadding{ 30 }, figureBaseline{ 129 }, detailTop{ 156 }, cellHeight{ 253 };
inline constexpr Px figureText{ 72 }, unitGap{ 12 };
inline constexpr TextPx unitText{ chrome::descriptionText };
// The word row labels the chart, so it has no rule above it. Larger interface
// text makes it taller, keeping the padding below the line.
inline constexpr Px wordsHeight{ 56 }, wordsPadding{ 12 };
inline constexpr Px graphHeight{ rowHeight + chartHeight + wordsHeight + cellHeight };
// Dense charts show every chapter. Past that, and in the sparse chart, a pager
// bar appears between the chart and the cells.
inline constexpr int wideChapters = 30, mediumChapters = 60, sparseBars = 20;
inline constexpr Px gapWide{ 8 }, gapMedium{ 6 }, gapNarrow{ 4 };
inline constexpr Px minimumBarHeight{ 20 }, minimumBarWidth{ 6 }, maximumBarWidth{ 64 },
        narrowBarWidth{ 16 };
inline constexpr Px sparseGap{ 12 };
inline constexpr Px outline{ 2 }, fillInset{ 4 }, narrowFillInset{ 2 };
// The Activity row under the cells. The chart gives up the height.
inline constexpr Px activityHeight{ 84 }, activityIconGap{ 18 }, activityColumnWidth{ 170 };
} // namespace chapters

namespace activity {
// Activity: today and the streak, the week's bars, figure cells, a month
// calendar, books, a book's progress, reading hours and milestones.
inline constexpr Px figureText{ 80 };
inline constexpr Px barGap{ 40 }, maximumBarWidth{ 96 }, valueGap{ 10 }, labelGap{ 14 };
inline constexpr Px dayGap{ 6 }, dayPadding{ 10 }, todayOutline{ 5 }, legendSwatch{ 26 };
inline constexpr Px yearInset{ 24 }, yearPadding{ 12 }, yearGap{ 3 };
inline constexpr Px rowHeight{ 156 }, progressWidth{ 250 }, progressHeight{ 16 };
inline constexpr Px sessionHeight{ 85 }, chartInset{ 74 };
inline constexpr Px badgeSize{ 100 }, badgeRule{ 3 };
inline constexpr Px milestoneTop{ 20 }, milestoneGap{ 16 }, milestoneBottom{ 28 },
        milestoneRow{ 150 }, milestoneRowGap{ 32 };
inline constexpr Px lineWidth{ 5 }, dotRadius{ 8 };
} // namespace activity

namespace list {
// Section strips keep the status strip's standard height.
inline constexpr Px headerHeight{ chrome::statusHeight.design() }, inset{ chrome::inset },
        gap{ chrome::textGap };
inline constexpr Px leadingWidth{ 72 }, lineInset{ 18 };
} // namespace list

namespace contents {
inline constexpr Px stripHeight{ list::headerHeight };
inline constexpr Px pageGap{ 24 }, indent{ 40 };
// The Settings button ignores taps this soon after a panel closes from the same spot.
// A first guess at a double tap on e-ink; not yet measured on a device.
inline constexpr int closeGuardMilliseconds = 400;
} // namespace contents

namespace reading {
// Reading chrome uses the same default for both strips, independently of control text.
inline constexpr Px defaultHeaderText{ 24 }, defaultFooterText{ 24 };

inline int textPixels(int size, bool footer)
{
    const int design =
            size + (footer ? defaultFooterText.design() - defaultHeaderText.design() : 0);
    // The strip text follows the interface text size in effect. The strip
    // keeps its height, so the page keeps its layout.
    return textPx(design);
}

inline int stripDesignHeight(int size)
{
    // Small through Medium share the same reading area.
    if (size <= 26)
        return 48;
    return 48 + 2 * (size - defaultHeaderText.design());
}

inline int stripHeight(int size, int extra = 0)
{
    return px(stripDesignHeight(size) + extra);
}

inline constexpr Px headerSide{ 28 }, headerTextGap{ 24 }, batteryGap{ 8 };
// The rule faces the screen edge and the fill faces the text.
inline constexpr Px progressEdgeInset{ 8 }, progressRuleHeight{ 3 }, progressFillHeight{ 4 },
        progressTextGap{ 4 };
inline constexpr Px progressRuleEdge = progressEdgeInset + progressRuleHeight;
inline constexpr Px progressHeight = progressRuleEdge + progressFillHeight + progressTextGap;
} // namespace reading

namespace headerFooter {
// The slot map is a short page: one-line slot rows, their text at the top
// and bottom edges as on the page, and a few lines between them.
inline constexpr Px mapRowHeight{ list::oneLine }, minimumBodyHeight{ 20 };
// Each slot is a dashed box around its text, so it reads as something to tap.
inline constexpr Px slotDash{ 4 };
inline constexpr TextPx valueText{ control::captionValueText }, emptyText{ chrome::captionText };
// Preset miniatures: a page, then its name in a block as tall as a segment,
// which grows with large text.
inline constexpr Px miniatureWidth{ 120 }, selectedBorder{ 5 };
inline constexpr Px miniatureTop{ spacing::section }, nameGap{ spacing::row };
inline constexpr TextPx nameHeight{ control::segmentHeight.design() };
inline constexpr Px namePadding{ control::segmentHorizontalPadding };
// Field rows are one-line list rows, as in Chapters. Described fields grow.
inline constexpr Px fieldRowHeight{ list::oneLine };
// Dashes stand for slot text inside a miniature; they are drawing sizes.
inline constexpr Px dashHeight{ 6 }, shortDash{ 22 }, longDash{ 46 };
// A sheet that would stop this close below the toolbar meets it instead, so
// the two heavy rules do not read as one thick line.
inline constexpr Px toolbarSnap{ spacing::section };

} // namespace headerFooter

namespace opening {
inline constexpr int hintDelayMilliseconds = 4000;
inline constexpr qreal referenceWidth = 402, referenceHeight = 543;
inline constexpr qreal brandText = 40.5, labelText = 14.25, hintText = 8;
inline const QRectF icon{ 172, 160, 58.5, 63 };
inline const QRectF cover{ 124, 112, 154, 231 };
inline constexpr qreal iconBarHeight = 6.5, iconBarPitch = 11.3, finalBarWidth = 42.3;
inline const QRectF brand{ 100, 242, 202, 58 };
inline const QRectF label{ 60, 412, 282, 24 };
inline const QRectF progress{ 102, 451, 198, 4.5 };
inline const QRectF hint{ 60, 468, 282, 18 };
inline constexpr qreal failureText = 23, handoffGap = 6, handoffIconDrop = 2;
inline const QRectF failureBrandIcon{ 172, 58, 58.5, 63 };
inline const QRectF failureBrand{ 100, 139, 202, 58 };
inline const QRectF failureIcon{ 183, 255, 36, 36 };
inline const QRectF failureLabel{ 28, 301, 346, 32 };
inline const QRectF backButton{ 28, 459, 346, 44 };
} // namespace opening

namespace actionMenu {
// A cover thumbnail in the menu header, 2:3 like a book cover.
inline constexpr Px thumbnailWidth{ 112 }, thumbnailHeight{ 168 };
} // namespace actionMenu

namespace notice {
// Card frames keep a two-pixel rule at every device density.
inline constexpr int cardBorder = 2;
inline constexpr Px backdropPitch{ 18 };
inline constexpr Px cardWidth{ 760 }, height{ 144 }, sideClearance{ 32 };
inline constexpr PxMargins cardMargins{ 32, 28, 32, 28 };
inline constexpr Px cardGap{ 20 }, headingGap{ 12 };
inline constexpr Px progressHeight{ 32 };
// Modal titles and descriptions are larger than Settings rows, so a dialog
// reads as its own text rather than as a row.
inline constexpr TextPx titleText{ 34 }, descriptionText{ 28 };

inline QRect centered(const QSize &size)
{
    const int w = qMin<int>(cardWidth, qMax(1, size.width() - 2 * sideClearance));
    return { (size.width() - w) / 2, (size.height() - height) / 2, w, height };
}
} // namespace notice

namespace syncChoice {
// The KOSync position choice: a jump graph over From, To, Device and Synced rows.
// Lines stay at least 4 px on a 300 ppi e-ink screen.
inline constexpr int pageJump = 12; // Larger jumps leave the page boxes for a track.
// The graph keeps the width it has on an e-reader card and is centered on wider cards.
inline constexpr Px graphWidth{ 688 };
inline constexpr Px graphGap{ 36 }, labelGap{ 14 }, rowGap{ 16 }, captionGap{ 36 }, ruleGap{ 22 },
        bottomGap{ 40 };
inline constexpr Px track{ 6 }, arrow{ 10 }, arrowHead{ 28 }, here{ 13 }, hereLine{ 5 };
inline constexpr Px tick{ 4 }, tickReach{ 14 }, minimumTickGap{ 14 }, dot{ 3 }, dotPitch{ 10 },
        trackEnd{ 32 };
inline constexpr Px pageWidth{ 40 }, pageHeight{ 54 }, pageGap{ 12 }, pageLine{ 2 },
        currentPageLine{ 5 }, jumpLine{ 5 }, jumpHead{ 18 }, jumpLift{ 36 }, startLine{ 3 },
        startDash{ 6 }, startReach{ 12 };
} // namespace syncChoice

namespace acknowledgments {
inline constexpr Px textMargin{ 12 }, captionGap{ 40 };
inline constexpr TextPx noticeText{ 24 };
} // namespace acknowledgments

namespace selection {
// A handle drag starts within handleHitRadius of the drawn dot, about 8 mm
// across. Over the selection menu card only the dot itself starts a drag.
// A held handle grows, so the finger sees what it moves.
inline constexpr Px outline{ 2 }, handleRadius{ 18 }, handlePressedRadius{ 24 },
        handleHitRadius{ 48 };
// The selection menu reopens this long after a handle is released, unless a
// handle is pressed again first.
inline constexpr int reopenMilliseconds = 1500;
} // namespace selection

namespace input {
// A long press on controls, lists and the library. Word lookup in the reader
// uses lookup::holdMilliseconds.
inline constexpr int longPressMilliseconds = 550;
} // namespace input

namespace lookup {
inline constexpr int heightPercent = 46, holdMilliseconds = 500;
// On a short screen the sheet can take up to this share, if the word stays clear.
inline constexpr int shortHeightPercent = 62;
inline constexpr Px moveTolerance{ 40 };
inline constexpr Px choiceHeight{ 72 };
} // namespace lookup

namespace links {
inline constexpr Px returnWidth{ 400 }, returnHeight{ 120 }, popupWidth{ 440 }, actionHeight{ 96 };
// Space between the two labels in the link reveal hint.
inline constexpr Px hintGap{ 24 };
// Revealed links: a tint and an outline around each link rectangle. Stacked
// links keep a gap between their outlines.
inline constexpr Px revealPadding{ 6 }, revealGap{ 6 }, revealOutline{ 2 };
} // namespace links

namespace search {
inline constexpr Px clearWidth{ 64 }, clearIcon{ 32 }, clearRight{ 20 };
inline constexpr int excerptLines = 2;
inline constexpr TextPx excerptText{ 32 };
inline constexpr Px captionTop{ list::lineInset }, excerptTop{ 58 }, rowBottom{ list::lineInset };
inline constexpr int excerptLineHeight = 130; // Percentage, independent of screen density.
inline constexpr Px emptyTop{ 48 }, emptyBottom{ 40 };
} // namespace search

} // namespace kobalt::ui::metrics
