#include "engine/blaze/adapter/engine_document.h"
#include "model/appearance.h"

#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include <lvdrawbuf.h>

#include <QGuiApplication>
#include <QTemporaryDir>
#include <cstdio>

namespace {
QRect ink(const QImage &image, bool red = false)
{
    QRect result;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto c = image.pixelColor(x, y);
            if (red ? c.red() > 180 && c.green() < 80 && c.blue() < 80
                    : c.red() < 80 && c.green() < 80 && c.blue() < 80) {
                result = result.united(QRect(x, y, 1, 1));
            }
        }
    }
    return result;
}

void open(kobalt::EngineDocument &model, const QByteArray &body, const QByteArray &css = {},
          QJsonObject saved = {}, QSize size = QSize(800, 1000), bool preceding = false,
          bool following = false, const QByteArray &before = "<p>Previous chapter.</p>",
          bool beforeLinear = true)
{
    QMap<QString, QByteArray> data{
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'><metadata><title>Page layout</title></metadata><manifest><item id='before' href='before.xhtml' media-type='application/xhtml+xml'/><item id='page' href='page.xhtml' media-type='application/xhtml+xml'/><item id='after' href='after.xhtml' media-type='application/xhtml+xml'/></manifest><spine>"
                  + QByteArray(!preceding             ? ""
                                       : beforeLinear ? "<itemref idref='before'/>"
                                                      : "<itemref idref='before' linear='no'/>")
                  + "<itemref idref='page'/>"
                  + QByteArray(following ? "<itemref idref='after'/>" : "")
                  + "</spine></package>" },
        { "after.xhtml", "<html><body><p>Next chapter.</p></body></html>" },
        { "before.xhtml", "<html><body>" + before + "</body></html>" },
        { "page.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p{margin:0;text-indent:0}" + css
                  + "</style></head><body>" + body + "</body></html>" }
    };
    const auto sizes = kobalt::test::resourceSizes(data);
    auto resources = kobalt::test::memoryResources(data);
    saved["font_pixels"] = saved.value("font_pixels").toInt(32);
    saved["margin_pixels"] = 0;
    saved["top_margin_pixels"] = saved.value("top_margin_pixels").toInt();
    saved["bottom_margin_pixels"] = saved.value("bottom_margin_pixels").toInt();
    QString error;
    require(model.openResources(resources, sizes, size, saved, &error), qPrintable(error));
}

QRect wordRect(kobalt::EngineDocument &doc, const QString &word)
{
    auto hits = doc.searchText(word, {}, 2).hits;
    require(hits.size() == 1, "Flex item missing or duplicated");
    const auto page = doc.pagesOf({ hits.first().start });
    require(page.size() == 1 && doc.go(page.first()), "Cannot navigate to flex item");
    const auto rects = doc.rangeRects(hits.first().start, hits.first().end);
    require(!rects.isEmpty(), "Flex item has no selection bounds");
    return rects.first();
}

// Ignore blank space at page breaks, but compare every row of painted pixels in order.
QVector<QImage> paintedRows(kobalt::EngineDocument &model)
{
    QVector<QImage> rows;
    for (int page = 0; page < model.pages(); ++page) {
        const auto image = model.image(page);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (qGray(image.pixel(x, y)) < 128) {
                    rows.append(image.copy(0, y, image.width(), 1));
                    break;
                }
            }
        }
    }
    return rows;
}

// Separate text nodes give each word an unambiguous source position after the styled line.
void boldReadingFirstLine()
{
    const QByteArray text = "When rain fell over town that night the last train left the station "
                            "and took our letters north.";
    auto split = text;
    split.replace(" ", " </span><span>");
    for (const auto &style : { "color:red", "color:red;font-weight:bold" }) {
        const auto css = QByteArray("p:first-line{") + style + "}";
        const QJsonObject settings{ { "bold_reading", "bold" }, { "text_alignment", "left" } };
        kobalt::EngineDocument prose(kobalt::test::readerFonts());
        kobalt::EngineDocument control(kobalt::test::readerFonts());
        open(prose, "<p>" + text + "</p>", css, settings, { 380, 600 });
        open(control, "<p><span>" + split + "</span></p>", css, settings, { 380, 600 });
        const auto page = prose.image(0);
        const auto firstLine = ink(page, true);
        require(!firstLine.isEmpty() && firstLine.bottom() < ink(page).top(),
                "The publisher color should apply to the first line only");
        require(prose.pages() == 1 && control.pages() == 1 && page == control.image(0),
                "Bold Reading lost or repeated text after a styled first line");
    }
}

void floatingInitialLineHeight()
{
    kobalt::readingPpi.store(96);

    struct Example
    {
        const char *description;
        const char *opening;
        const char *selector;
        const char *style;
        const char *bookLineHeight;
        const char *lineHeightSelector = nullptr;
    };

    const Example examples[] = {
        { "First letter with negative margins and first-line styling", "<p class='prose'>E",
          ".prose:first-letter",
          "float:left;font-size:2.98em;margin:-.21em .1em -.3em 0;text-shadow:1.5px 1.5px 4px #808080",
          "normal" },
        { "Nested floated span inherits the book's unitless line height",
          "<p class='prose'><em><span class='initial'>E</span></em>", ".initial",
          "float:left;font-size:3em;margin-right:.1em", "1.25" },
        { "Right float inherits the book's percentage as a computed length",
          "<p class='prose' dir='rtl'><span class='initial'>E</span>", ".initial",
          "float:inline-start;font-size:3em;margin-left:.1em", "125%" },
        { "Block element floats beside prose", "<div class='prose'><div class='initial'>E</div>",
          ".initial", "float:left;font-size:3em;margin-right:.1em", "normal" },
        { "Paragraph inside a floated wrapper keeps the book's line height",
          "<div class='prose'><div class='initial'><p>E</p></div>", ".initial",
          "float:left;font-size:3em;margin-right:.1em", "normal", ".initial > p" },
        { "Explicit line height on a floated letter takes precedence", "<p class='prose'>E",
          ".prose::first-letter", "float:left;font-size:3em;line-height:.8", "1.25" },
    };

    for (const auto &example : examples) {
        const QByteArray opening(example.opening);
        const QByteArray body = "<h2>Chapter</h2>" + opening
                + "very reader can turn the same page and see where the opening letter ends. "
                + QByteArray("The second and third lines wrap around the initial. ").repeated(5)
                + (opening.startsWith("<p") ? "</p>" : "</div>");
        const QByteArray authorLineHeight(example.bookLineHeight);
        const QByteArray css = ".prose{line-height:" + authorLineHeight
                + "}.prose:first-line{font-variant:small-caps;text-shadow:.5px .5px 1px #808080} "
                + example.selector + "{" + example.style + ";color:red}";
        const QByteArray referenceLineHeight =
                authorLineHeight.endsWith('%') ? QByteArray("40px") : authorLineHeight;
        for (const int spacing : { 100, 150, 200 }) {
            const QJsonObject settings{ { "line_spacing", spacing },
                                        { "line_spacing_version", 1 },
                                        { "reduce_chapter_spacing", false } };
            auto paint = [&](const QByteArray &rules, const QByteArray &userRules = {}) {
                kobalt::EngineDocument model(kobalt::test::readerFonts());
                model.setUserStyleSheet(userRules);
                open(model, body, rules, settings, { 420, 800 });
                return model.image(0);
            };
            const auto actual = paint(css);
            const bool explicitLineHeight = QByteArray(example.style).contains("line-height:");
            const QByteArray selector(example.lineHeightSelector ? example.lineHeightSelector
                                                                 : example.selector);
            const auto reference =
                    paint(css,
                          selector + "{line-height:"
                                  + (explicitLineHeight ? QByteArray(".8") : referenceLineHeight)
                                  + " !important}");
            const auto initial = ink(actual, true);
            require(!initial.isEmpty(), "Test initial did not render");
            const bool right = QByteArray(example.style).contains("inline-start");
            require((initial.center().x() > actual.width() / 2) == right,
                    "The initial floated to the wrong side of the prose");
            require(actual == reference, example.description);
            if (explicitLineHeight) {
                const auto inherited = paint(css + example.selector + "{line-height:inherit}");
                require(ink(actual, true) != ink(inherited, true),
                        "An explicit initial line height rendered like the inherited value");
            }
        }
    }
}

void chapterOpeningInitial()
{
    kobalt::readingPpi.store(300);
    const QByteArray opening = "very afternoon the reader opens the book to the same chapter. "
            + QByteArray("The second and third lines wrap around the initial. ").repeated(5);
    const QByteArray floatStyle =
            "{float:left;font-size:2.98em;margin:-.45em .1em -.3em 0;color:red}";
    const auto example = [&](const QByteArray &body, const QByteArray &css, bool reduceSpacing) {
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        open(model, body, css,
             { { "line_spacing", 150 },
               { "line_spacing_version", 1 },
               { "font_pixels", 44 },
               { "reduce_chapter_spacing", reduceSpacing } },
             { 1072, 1448 }, true);
        const auto wholePage = model.image(1);
        model.setChapterSlices(1);
        QString error;
        require(model.showSpineItems(1, 1, &error), qPrintable(error));
        const auto sliced = model.image(0);
        require(sliced == wholePage,
                qPrintable(QString("The chapter slice changed the opening float (reduced=%1, "
                                   "whole float y=%2, slice float y=%3, whole prose y=%4, "
                                   "slice prose y=%5): %6")
                                   .arg(reduceSpacing)
                                   .arg(ink(wholePage, true).top())
                                   .arg(ink(sliced, true).top())
                                   .arg(ink(wholePage).top())
                                   .arg(ink(sliced).top())
                                   .arg(QString::fromLatin1(css))));
        return wholePage;
    };
    const QByteArray chapterMargin = ".prose{margin-top:2em}";
    const QByteArray blockOpening = "<section class='prose'>";
    const QByteArray blockInitial = "<div class='initial'>E</div><p>" + opening + "</p></section>";
    const QByteArray blockStyle = chapterMargin + ".initial" + floatStyle;
    const std::pair<QByteArray, QByteArray> openings[] = {
        { "<p class='prose'>E" + opening + "</p>",
          chapterMargin + ".prose:first-letter" + floatStyle },
        { blockOpening + blockInitial, blockStyle },
        { blockOpening + blockInitial, blockStyle + ".prose p{margin-top:1em}" },
        { blockOpening + blockInitial, blockStyle + ".initial{margin-top:0}.prose p{clear:left}" },
        { blockOpening + blockInitial, blockStyle + ".prose p{margin-top:1em;clear:right}" },
        { blockOpening + "<div class='ornament'>*</div>" + blockInitial,
          blockStyle + ".ornament{float:right;color:blue}" },
    };
    for (const auto &fixture : openings) {
        const auto &body = fixture.first;
        const auto &css = fixture.second;
        const auto fullPage = example(body, css, false);
        const auto reducedPage = example(body, css, true);
        const auto full = ink(fullPage, true);
        const auto reduced = ink(reducedPage, true);
        require(!full.isEmpty(), "Test float did not render on the chapter's first page");
        require(reduced.size() == full.size(), "Reducing chapter-start spacing clipped the float");
        require(reduced.top() < full.top(),
                "Chapter-start spacing kept the entire publisher margin");
        require(reduced.top() - ink(reducedPage).top() == full.top() - ink(fullPage).top(),
                "Reducing chapter-start spacing moved the prose relative to the float");
    }
}

void nonFloatingInitials()
{
    kobalt::readingPpi.store(96);
    const QByteArray body = "<h2>Chapter</h2><p class='prose'>Every afternoon the reader opens "
                            "the book to the same chapter. "
            + QByteArray("The second and third lines wrap around the initial. ").repeated(5)
            + "</p>";
    auto paint = [&](const QByteArray &style, bool normalize = false) {
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        open(model, body, ".prose::first-letter{color:red;" + style + "}",
             { { "line_spacing", 150 },
               { "line_spacing_version", 1 },
               { "beautifier_initials", normalize } },
             { 420, 800 });
        const auto image = model.image(0);
        const auto initial = ink(image, true);
        const auto bodyTop = ink(image.copy(220, 0, image.width() - 220, image.height())).top();
        return initial.translated(0, -bodyTop);
    };
    const auto plain = paint("");
    const auto inlineInitial = paint("font-size:2em");
    const auto sunk = paint("initial-letter:2");
    const auto raised = paint("initial-letter:3 1");
    require(!plain.isEmpty() && inlineInitial.height() > plain.height(),
            "Enlarged non-floating initial did not render at its authored size");
    require(sunk.height() > inlineInitial.height() && raised.height() > sunk.height(),
            "CSS initial-letter dropped and raised sizes did not render");
    require(raised.bottom() < sunk.bottom(),
            "A raised initial sank below a two-line dropped initial");
    require(paint("initial-letter:2", true) == plain,
            "Opening-letter normalization did not remove initial-letter layout");
}

// At 150% spacing each prose line has at least one blank row below its ink.
QVector<QRect> openingProseLines(const QImage &page)
{
    QVector<QRect> lines;
    QRect line;
    for (int y = 0; y < page.height(); ++y) {
        const auto row = ink(page.copy(0, y, page.width(), 1)).translated(0, y);
        if (!row.isEmpty()) {
            line = line.united(row);
        } else if (!line.isEmpty()) {
            lines.append(line);
            if (lines.size() == 4)
                break;
            line = {};
        }
    }
    require(lines.size() == 4, "Opening excerpt did not produce four separate lines of prose");
    return lines;
}

void reportedOpeningInitials()
{
    kobalt::readingPpi.store(300);
    const QJsonObject settings{ { "font_face", "Libron" },
                                { "font_pixels", 42 },
                                { "text_alignment", "left" },
                                { "hyphenation", "off" },
                                { "margin_pixels", 48 },
                                { "top_margin_pixels", 42 },
                                { "bottom_margin_pixels", 42 },
                                { "line_spacing_version", 1 },
                                { "reduce_chapter_spacing", true },
                                { "normalize_page_margins", true },
                                { "normalize_body_font_size", true },
                                { "beautifier_initials", false } };
    const auto openExcerpt = [&](kobalt::EngineDocument &doc, const QByteArray &body,
                                 const QByteArray &css, int spacing) {
        auto appearance = settings;
        appearance["line_spacing"] = spacing;
        const auto files = kobalt::test::epub(
                { { "chapter.xhtml",
                    "<html xmlns='http://www.w3.org/1999/xhtml' xml:lang='en'>"
                    "<head><style>"
                            + css + "</style></head><body>" + body + "</body></html>" } },
                { "Chapter opener", "en" });
        QString error;
        require(doc.openResources(kobalt::test::memoryResources(files),
                                  kobalt::test::resourceSizes(files), { 1072, 1448 }, appearance,
                                  &error),
                qPrintable(error));
    };
    kobalt::EngineDocument doc(kobalt::test::readerFonts());

    // The opening paragraph from both NickelTypeFix 10-openers chapters. The ornament
    // and heading are omitted. Red isolates the initial from the ink of the prose.
    const QByteArray alice =
            "</span><span class='koboSpan' id='kobo.1.1'>lice was beginning to get very tired of "
            "sitting by her sister on the bank, and of having nothing to do: once or twice she "
            "had peeped into the book her sister was reading, but it had no pictures or "
            "conversations in it, “and what is the use of a book,” thought Alice “without "
            "pictures or conversations?”</span></p></div></div>";
    const QByteArray aliceOpening =
            "<div id='book-columns'><div id='book-inner'><p class='first'><span class='";
    const QByteArray aliceCss =
            "body{font-family:serif;line-height:1.4;margin:0}"
            "p{margin:0;text-indent:1.1em;orphans:2;widows:2}p.first{text-indent:0}"
            ".initial{font-size:2.6em;color:red}"
            ".floating{font-size:2.6em;float:left;margin-right:.08em;color:red}";
    openExcerpt(doc, aliceOpening + "initial'>A" + alice, aliceCss, 150);
    const auto inlinePage = doc.image(0);
    const auto inlineLines = openingProseLines(inlinePage);
    const auto inlineCap = ink(inlinePage, true);
    require(inlineCap.height() > inlineLines[0].height()
                    && inlineCap.bottom() >= inlineLines[0].top()
                    && inlineCap.bottom() < inlineLines[1].top(),
            "10-openers inline A lost its size or left the first line");
    const int firstGap = inlineLines[1].top() - inlineLines[0].top();
    require(qAbs(firstGap - (inlineLines[2].top() - inlineLines[1].top())) <= 1
                    && qAbs(firstGap - (inlineLines[3].top() - inlineLines[2].top())) <= 1,
            "10-openers inline A changed the gap below the first line");

    openExcerpt(doc, aliceOpening + "floating'>A" + alice, aliceCss, 150);
    const auto floatedPage = doc.image(0);
    const auto floatedCap = ink(floatedPage, true);
    require(floatedCap.size() == inlineCap.size(), "10-openers floated A lost part of its glyph");
    const auto floatedLines = openingProseLines(floatedPage);
    require(floatedCap.bottom() >= floatedLines[1].top()
                    && floatedCap.bottom() <= floatedLines[1].bottom(),
            "10-openers floated A did not align with the second line");
    require(floatedLines[0].left() > floatedCap.right()
                    && floatedLines[1].left() > floatedCap.right(),
            "10-openers prose overlapped the floated A");

    // The first paragraph and author CSS from the #475 reproduction.
    const QByteArray report =
            "<p class='p-drop'>Every afternoon the reader opens the book to the same chapter "
            "and reads a few pages before the light fades. Across the room a quiet clock marks "
            "the time. The door is open and the air moves through the hall. Across the room a "
            "quiet clock marks the time. The door is open and the air moves through the hall. </p>";
    const QByteArray reportCss =
            ".p-drop {text-indent:0}"
            ".p-drop:first-letter{float:left; font-size:2.98em; margin:-.21em .1em -.3em 0; "
            "text-shadow:1.5px 1.5px 4px #808080;color:red;}"
            ".p-drop:first-line{font-variant:small-caps; text-shadow:.5px .5px 1px #808080;}";
    openExcerpt(doc, report, reportCss, 100);
    const auto reportedCap = ink(doc.image(0), true);
    // At 100% prose ink can touch between lines. Select from immediately after the E
    // through the next two lines to obtain their bounds regardless of word wrapping.
    const auto prose =
            doc.searchPage(
                       "very afternoon the reader opens the book to the same chapter and reads a few pages",
                       0)
                    .hits;
    require(prose.size() == 1, "#475 opening prose could not be selected");
    const auto lines = doc.rangeRects(prose.first().start, prose.first().end);
    require(lines.size() >= 2 && lines[0].top() < lines[1].top(),
            "#475 opening prose did not span two lines");
    require(reportedCap.bottom() >= lines[1].top() && reportedCap.bottom() <= lines[1].bottom(),
            "#475 opening E did not align with the second line");
    require(lines[0].left() > reportedCap.right() && lines[1].left() > reportedCap.right(),
            "#475 prose overlapped the floated E");
    // Move the same float away from the top of the page to get its unclipped size.
    openExcerpt(doc, "<p>Previous line.</p>" + report, reportCss, 100);
    const auto unclippedCap = ink(doc.image(0), true);
    require(!unclippedCap.isEmpty() && reportedCap.size() == unclippedCap.size(),
            "#475 opening E was clipped");
}

void inlineBoxAcrossPages()
{
    kobalt::readingPpi.store(96);
    QByteArray rows;
    for (int i = 1; i <= 12; ++i)
        rows += "<tr><td>Row " + QByteArray::number(i)
                + "</td><td><span>First line</span><br/>Second line</td></tr>";
    const auto body = "<div class='wrapper'><table>" + rows + "</table></div>";
    const QByteArray css = ".wrapper,td span{display:inline-block}td{vertical-align:top}";
    const QJsonObject margins{ { "top_margin_pixels", 36 }, { "bottom_margin_pixels", 36 } };
    kobalt::EngineDocument paged(kobalt::test::readerFonts()), whole(kobalt::test::readerFonts());
    open(paged, body, css, margins, QSize(500, 420));
    open(whole, body, css, margins, QSize(500, 3000));
    require(paged.pages() >= 3 && whole.pages() == 1, "Inline table did not span the test pages");
    const auto reference = paintedRows(whole);
    require(!reference.isEmpty() && paintedRows(paged) == reference,
            "Splitting an inline table repeated or lost painted rows");

    kobalt::EngineDocument badge(kobalt::test::readerFonts());
    open(badge, "<div><span>Glyph</span></div>",
         "span{display:inline-block;font-size:1.6em;margin-top:-0.65em}", margins, QSize(500, 420));
    const auto bounds = ink(badge.image(0));
    require(!bounds.isEmpty() && bounds.top() < margins.value("top_margin_pixels").toInt(),
            "A fitting inline box lost its overhang into the top margin");
}

void inlineVerseBreaks()
{
    QByteArray body = "<section><blockquote>";
    for (int i = 0; i < 20; ++i)
        body += "<p>Morning glides gently</p>";
    body += "</blockquote></section>";
    const QByteArray css = "section{text-align:center}blockquote{display:inline-block;"
                           "max-width:80%;margin:3em auto 0;text-align:left;font-style:italic}";
    kobalt::EngineDocument whole(kobalt::test::readerFonts());
    open(whole, body, css, {}, QSize(500, 1800));
    require(whole.pages() == 1, "Verse reference spans pages");
    const auto reference = paintedRows(whole);
    for (int height : { 284, 297, 313 }) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, css, {}, QSize(500, height));
        require(doc.pages() > 2, "Verse fixture fits on too few pages");
        require(paintedRows(doc) == reference, "Paginating verse changed its painted rows");
        for (int i = 0; i + 1 < doc.pages(); ++i) {
            const auto page = doc.image(i);
            const auto next = doc.image(i + 1);
            require(ink(page.copy(0, page.height() - 1, page.width(), 1)).isEmpty()
                            || ink(next.copy(0, 0, next.width(), 1)).isEmpty(),
                    "Page break bisected a verse line");
        }
    }
}

void longVerse()
{
    kobalt::readingPpi.store(96);
    const auto read = [&](const QByteArray &style, int count) {
        const auto body = "<section><blockquote>" + QByteArray("<p>Verse</p>").repeated(count - 1)
                + "<p>Kingfisher</p></blockquote></section>";
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, "blockquote{display:" + style + ";margin:0}p{line-height:40px}", {},
             QSize(500, 800));
        const int last = doc.pages() - 1;
        require(last >= 0 && doc.go(last), "Cannot reach the last page of verse");
        const auto hits = doc.searchPage("Kingfisher", last).hits;
        require(hits.size() == 1, "The last verse is missing from the final page");
        const auto rects = doc.rangeRects(hits.first().start, hits.first().end);
        require(!rects.isEmpty() && !ink(doc.image(last).copy(rects.first())).isEmpty(),
                "The last verse must remain visible on the final page");
        return doc.pages();
    };
    // At 40px per line, these cross the signed and unsigned 16-bit limits.
    for (int count : { 900, 1800 }) {
        const int reference = read("block", count);
        require(reference > 40 && read("inline-block", count) == reference,
                "An inline block must keep the full height of a long poem");
        if (count == 1800) {
            for (const auto *align : { "top", "bottom" })
                require(read(QByteArray("inline-block;vertical-align:") + align, count)
                                == reference,
                        "A vertical alignment must not truncate a long poem");
        }
    }
}

void tallTableBreaks()
{
    kobalt::readingPpi.store(96);
    QByteArray lines;
    for (int i = 0; i < 13; ++i)
        lines += "<p>Verse " + QByteArray::number(i) + "</p>";
    const auto table = "<table><tr><td>" + lines + "</td></tr></table>";
    QByteArray linked;
    for (int i = 0; i < 13; ++i)
        linked += "<p>Verse <a href='#n'>" + QByteArray::number(i) + "</a></p>";

    struct Fixture
    {
        const char *name;
        QByteArray body;
        QByteArray css;
    };

    const Fixture fixtures[]{
        { "inline-table", table, "table{display:inline-table}" },
        { "wrapped-table", "<div>" + table + "</div>", "div{display:inline-block}" },
        { "two-columns", "<table><tr><td>" + lines + "</td><td>" + lines + "</td></tr></table>",
          "" },
        { "offset-columns", "<table><tr><td>" + lines + "</td><td>" + lines + "</td></tr></table>",
          "td{vertical-align:top;padding:0}td+td{padding-top:1px}" },
        { "short-cell", "<table><tr><td>" + lines + "</td><td>Header</td></tr></table>", "" },
        // Without page notes, links must not keep the row from breaking between lines.
        { "linked-columns",
          "<table><tr><td>s.1</td><td>" + linked + "</td></tr></table><p id='n'>Note</p>", "" }
    };
    for (const auto &fixture : fixtures) {
        kobalt::EngineDocument whole(kobalt::test::readerFonts());
        open(whole, fixture.body, fixture.css, {}, QSize(500, 1800));
        require(whole.pages() == 1, "Reference table spans pages");
        const auto reference = paintedRows(whole);
        require(!reference.isEmpty(), "Table has no ink");
        for (int h : { 264, 283, 305 }) {
            kobalt::EngineDocument paged(kobalt::test::readerFonts());
            open(paged, fixture.body, fixture.css, {}, QSize(500, h));
            require(paged.pages() > 1, "Table fixture fits the page");
            require(paintedRows(paged) == reference, "Page break lost or repeated table ink");
            for (int page = 0; page + 1 < paged.pages(); ++page) {
                auto a = paged.image(page), b = paged.image(page + 1);
                require(ink(a.copy(0, h - 1, 500, 1)).isEmpty()
                                || ink(b.copy(0, 0, 500, 1)).isEmpty(),
                        fixture.name);
            }
        }
    }
}

// The taller cell sets the line positions. The other starts on its first or second line.
void staggeredTableColumns(bool longerLeft)
{
    kobalt::readingPpi.store(96);
    QByteArray body = "<table><tr>";
    for (int column = 0; column < 2; ++column) {
        body += "<td>";
        const auto name = column == 0 ? "Left" : "Right";
        const int lines = longerLeft && column == 0 ? 25 : 24;
        for (int i = 0; i < lines; ++i)
            body += QByteArray("<p>") + name + QByteArray::number(i) + " Egypq</p>";
        body += "</td>";
    }
    body += "</tr></table>";
    const QByteArray css = "table{width:100%;border-spacing:0}td{width:50%;vertical-align:top;"
                           "padding:0}td+td{padding-top:.75em}";
    const QJsonObject settings{ { "line_spacing", 150 }, { "line_spacing_version", 1 } };
    kobalt::EngineDocument whole(kobalt::test::readerFonts()), paged(kobalt::test::readerFonts());
    const auto aligned = longerLeft ? "td+td{padding-top:1.5em}" : "td{padding-top:.75em}";
    open(whole, body, css + aligned, settings, { 500, 1800 });
    open(paged, body, css, settings, { 500, 264 });
    require(whole.pages() == 1 && paged.pages() > 2, "Expected a multi-page row");
    QVector<QImage> pages;
    for (int page = 0; page < paged.pages(); ++page) {
        pages.append(paged.image(page));
        const auto bounds = ink(pages.last());
        require(!bounds.isEmpty() && bounds.top() > 0
                        && bounds.bottom() < pages.last().height() - 1,
                "A page cut through a letter in a staggered column");
    }
    require(paintedRows(paged) == paintedRows(whole), "Staggered table lost or repeated text");
    paged.setChapterSlices(1);
    QString error;
    require(paged.showSpineItems(0, 0, &error), qPrintable(error));
    require(paged.pages() == pages.size(), "Chapter layout moved a table break");
    for (int page = 0; page < paged.pages(); ++page)
        require(paged.image(page) == pages[page], "Chapter layout changed a table page");
}

void flexRows()
{
    kobalt::readingPpi.store(96);
    const QByteArray body = "<div class='row'><span>Alpha</span><span>Bravo</span>"
                            "<span>Charlie</span></div>";
    const QByteArray css = ".row{display:flex;flex-wrap:wrap;justify-content:center;gap:6px 10px}"
                           ".row span{width:110px}";
    for (int width : { 410, 260, 200 }) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, css, {}, QSize(width, 600));
        const QRect a = wordRect(doc, "Alpha"), b = wordRect(doc, "Bravo"),
                    c = wordRect(doc, "Charlie");
        std::printf("Flex rows at %d: (%d,%d) (%d,%d) (%d,%d)\n", width, a.x(), a.y(), b.x(), b.y(),
                    c.x(), c.y());
        require(width >= 260 ? (a.y() == b.y() && b.x() - a.x() == 120) : a.y() < b.y(),
                "Flex items did not fit or wrap at the expected width");
        require(width == 410 ? c.y() == a.y() : c.y() > b.y(), "Final flex item on wrong line");
        const int count = width == 410 ? 3 : width == 260 ? 2 : 1;
        require(qAbs(a.x() - (width - count * 110 - (count - 1) * 10) / 2) <= 2,
                "Row is not centered");
    }
    const QByteArray labels = "<p class='row'><span>Alpha</span><span>Bravo</span></p>";
    kobalt::EngineDocument margin(kobalt::test::readerFonts()), gap(kobalt::test::readerFonts());
    open(margin, labels, ".row{display:flex}.row span:first-child{margin-right:1em}", {},
         QSize(360, 144));
    open(gap, labels, ".row{display:flex;gap:1em}", {}, QSize(360, 144));
    require(margin.image(0) == gap.image(0),
            "A margin between two text items gives the same pixels as an equal gap");
    kobalt::EngineDocument grow(kobalt::test::readerFonts());
    open(grow, body,
         ".row{display:flex}.row span{flex:1 1 0%;min-width:0}"
         ".row span:first-child{flex-grow:2}",
         {}, QSize(400, 600));
    const auto ga = wordRect(grow, "Alpha"), gb = wordRect(grow, "Bravo"),
               gc = wordRect(grow, "Charlie");
    require(ga.y() == gc.y() && gb.x() - ga.x() == 200 && gc.x() - gb.x() == 100,
            "Flex factors did not distribute row space in a 2:1:1 ratio");
    kobalt::EngineDocument shrink(kobalt::test::readerFonts());
    open(shrink, body,
         ".row{display:flex}.row span{flex:0 1 150px;min-width:0}"
         ".row span:first-child{flex-shrink:2}",
         {}, QSize(330, 600));
    const auto sa = wordRect(shrink, "Alpha"), sb = wordRect(shrink, "Bravo"),
               sc = wordRect(shrink, "Charlie");
    require(sa.y() == sc.y() && sb.x() - sa.x() == 90 && sc.x() - sb.x() == 120,
            "Negative free space was not shared by the scaled shrink factors");
    kobalt::EngineDocument tall(kobalt::test::readerFonts());
    open(tall,
         "<div class='row'><div>First" + QByteArray("<br/>continuation").repeated(40)
                 + "<br/>Last</div><div>Second</div></div>",
         ".row{display:flex;flex-wrap:wrap}.row>div{width:150px}", {}, QSize(400, 480));
    const auto firstPage = tall.pagesOf({ tall.searchText("First", {}, 2).hits.value(0).start });
    const auto lastPage = tall.pagesOf({ tall.searchText("Last", {}, 2).hits.value(0).start });
    require(firstPage.size() == 1 && lastPage.size() == 1 && firstPage.first() < lastPage.first(),
            "A tall flex item lost its page breaks");
    wordRect(tall, "First");
    wordRect(tall, "Last");
    wordRect(tall, "Second");
    // The fill gives the border box independently of glyph bearings.
    const auto redItem = [&](QByteArray display, QByteArray container, QByteArray first,
                             QByteArray second, bool inlineBox = false) {
        kobalt::EngineDocument page(kobalt::test::readerFonts());
        const QByteArray group = "<span class='group'><span class='first'>A</span>"
                                 "<span class='second'>B</span></span>";
        const auto body = inlineBox ? "<p>X " + group + " Z</p>" : group;
        open(page, body,
             ".group{display:" + display + ";" + container
                     + "}.first,.second{height:32px;font-size:16px;line-height:24px}"
                       ".first{"
                     + first + "}.second{background:red;" + second + "}",
             {}, QSize(400, 240));
        return ink(page.image(0), true);
    };
    require(redItem("flex", "", "width:64px;margin-right:1em", "width:80px")
                    == QRect(80, 0, 80, 32),
            "A right margin separates items on the same flex line");
    require(redItem("flex", "gap:4px", "width:64px;margin:0 8px", "margin-left:12px;flex:1")
                    == QRect(96, 0, 304, 32),
            "Subtract item margins and the gap before distributing row space");
    require(redItem("flex", "width:150px;flex-wrap:wrap", "width:64px;margin-right:16px",
                    "width:80px")
                    == QRect(0, 32, 80, 32),
            "Include the right margin when deciding whether the second item fits");
    require(redItem("flex", "flex-direction:row-reverse", "width:64px;margin-left:12px",
                    "width:80px;margin-right:4px")
                    == QRect(240, 0, 80, 32),
            "A reversed row preserves physical left and right margins");
    require(redItem("flex", "justify-content:center", "width:64px", "width:80px;margin-left:auto")
                    == QRect(320, 0, 80, 32),
            "An auto margin absorbs free space before justification");
    require(redItem("flex", "", "width:64px", "width:80px;margin:0 auto") == QRect(192, 0, 80, 32),
            "Two auto margins share the same line's free space equally");
    require(redItem("flex", "flex-direction:row-reverse", "width:64px",
                    "width:80px;margin-right:auto")
                    == QRect(0, 0, 80, 32),
            "A reversed row preserves the physical side of an auto margin");
    require(redItem("flex", "", "flex:1;min-width:0", "width:80px;margin-left:auto")
                    == QRect(320, 0, 80, 32),
            "Flex growth takes its share before resolving auto margins");
    require(redItem("flex", "width:140px;flex-wrap:wrap", "width:64px",
                    "width:80px;margin-left:auto")
                    == QRect(60, 32, 80, 32),
            "Resolve auto margins separately on a wrapped line");
    const auto limited =
            redItem("flex", "width:320px", "width:40px;min-width:25%", "flex:1;max-width:50%");
    require(limited == QRect(80, 0, 160, 32),
            qPrintable(QString("Expected adjacent items constrained by the row, got %1,%2 %3x%4")
                               .arg(limited.x())
                               .arg(limited.y())
                               .arg(limited.width())
                               .arg(limited.height())));
    require(redItem("flex", "align-items:center;gap:12px", "width:64px;height:64px", "width:160px")
                    == QRect(76, 16, 160, 32),
            "Center a label beside a taller item");
    require(redItem("flex",
                    "flex-direction:column;align-items:center;gap:12px;height:140px;"
                    "justify-content:center",
                    "width:180px", "width:120px")
                    == QRect(140, 76, 120, 32),
            "Center a stack within a definite height");
    require(redItem("flex", "", "width:25%", "flex:1;min-width:0") == QRect(100, 0, 300, 32),
            "Resolve percentage flex item width against the row");
    require(redItem("flex", "", "flex:0 1 600px;min-width:0", "flex:0 1 200px;min-width:0")
                    == QRect(300, 0, 100, 32),
            "Shrink in proportion to the original bases");
    require(redItem("flex", "", "width:240px", "width:240px") == QRect(200, 0, 200, 32),
            "Short labels can shrink below a specified width");
    require(redItem("flex", "", "width:25%;min-width:160px", "flex:1;min-width:0")
                    == QRect(160, 0, 240, 32),
            "A percentage width respects an explicit minimum");
    require(redItem("flex",
                    "flex-direction:column;height:140px;align-items:center;justify-content:center",
                    "width:80px", "width:50%;padding:0 10px;box-sizing:content-box")
                    == QRect(90, 70, 220, 32),
            "Center the padded percentage border box");
    const QRect padded =
            redItem("flex", "", "width:400px;padding:0 122px;box-sizing:border-box", "width:400px");
    require(padded.x() > 244 && padded.right() == 399 && padded.y() == 0,
            "Keep the word and its padding inside the minimum border-box width");
    require(redItem("flex", "width:300px", "flex:1 1 100px;min-width:160px",
                    "flex:1 1 100px;max-width:110px")
                    == QRect(190, 0, 110, 32),
            "Redistribute growth after freezing only the limiting maximum");
    require(redItem("flex", "width:300px", "flex:1 1 100px;min-width:190px",
                    "flex:1 1 100px;max-width:140px")
                    == QRect(190, 0, 110, 32),
            "Redistribute growth after freezing only the limiting minimum");
    require(redItem("flex", "", "flex:1 1 600px;max-width:100px;min-width:0",
                    "flex:1 1 0%;min-width:0")
                    == QRect(100, 0, 300, 32),
            "Freeze an item already above its maximum before sharing growth");
    require(redItem("inline-flex", "gap:8px", "flex:0 0 64px", "flex:0 0 80px", true)
                    == redItem("inline-flex", "gap:8px", "width:64px", "width:80px", true),
            "Include fixed flex bases in an inline row's natural width");
    require(redItem("inline-flex", "gap:8px", "flex:0 0 64px", "flex:0 0 80px;margin-left:auto",
                    true)
                    == redItem("inline-flex", "gap:8px", "width:64px", "width:80px", true),
            "Auto margins contribute zero to an inline row's natural width");
    const auto fixed = redItem("inline-flex", "width:152px;gap:8px;vertical-align:top",
                               "width:64px", "width:80px", true);
    const auto natural =
            redItem("inline-flex", "gap:8px;vertical-align:top", "width:64px", "width:80px", true);
    require(fixed == natural && fixed.width() == 80 && fixed.x() > 72,
            "The natural inline flex width must include both items and their gap");
    kobalt::EngineDocument direct(kobalt::test::readerFonts()),
            wrapped(kobalt::test::readerFonts());
    const QByteArray headingCss = "h2{display:flex;justify-content:center;text-align:left}";
    open(direct, "<h2>Chapter</h2>", headingCss, {}, QSize(400, 240));
    open(wrapped, "<h2><span>Chapter</span></h2>", headingCss, {}, QSize(400, 240));
    require(wordRect(direct, "Chapter") == wordRect(wrapped, "Chapter")
                    && qAbs(wordRect(direct, "Chapter").center().x() - 200) < 4,
            "Center a text-only flex heading as an anonymous item");
    QRect firstBox;
    for (int width : { 300, 400 }) {
        kobalt::EngineDocument single(kobalt::test::readerFonts());
        open(single, "<div><span>Alpha</span></div>", "div{display:flex}span{background:red}", {},
             QSize(width, 240));
        const auto box = ink(single.image(0), true);
        require(box.x() == 0 && box.width() > 0 && box.width() < width
                        && (firstBox.isNull() || box == firstBox),
                "A start-aligned flex item keeps its content width");
        firstBox = box;
    }
    const QByteArray poem = "<div class='poem'><div><p>Opening</p><p>Verse</p></div></div>";
    kobalt::EngineDocument doc(kobalt::test::readerFonts());
    open(doc, poem, ".poem{display:flex;justify-content:center}", {}, QSize(410, 600));
    const auto opening = wordRect(doc, "Opening"), verse = wordRect(doc, "Verse");
    require(qAbs(opening.center().x() - 205) <= 3 && opening.x() == verse.x(),
            "Center the poem while keeping its verse left aligned");
    kobalt::EngineDocument plain(kobalt::test::readerFonts()), unused(kobalt::test::readerFonts());
    open(plain, poem);
    open(unused, poem,
         ".absent{display:flex;flex-wrap:wrap}.poem{display:flex;display:block;"
         "justify-content:center}@supports(display:flex){.poem{display:none}}");
    require(plain.image(0) == unused.image(0), "An unmatched flex rule changed ordinary blocks");
}

void objectFallbackText()
{
    kobalt::EngineDocument doc(kobalt::test::readerFonts());
    auto files = kobalt::test::engineBook(true, 1, 1);
    files["OEBPS/book.opf"].replace(
            "</manifest>",
            "<item id='art' href='a.tif' media-type='image/tiff' fallback='colors'/></manifest>");
    files["OEBPS/c1.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>Start "
            "<object data='a.mp4' type='video/mp4'>Transcript</object>"
            " <object data='b.tif' type='image/tiff'>Description</object>"
            " <object data='c.AVIF'>Hidden text</object>"
            " <object data='a.tif' type='image/tiff'>Hidden alternative</object> End</p>"
            "</body></html>";
    QString error;
    require(doc.openResources(kobalt::test::memoryResources(files),
                              kobalt::test::resourceSizes(files), QSize(800, 1000), {}, &error),
            qPrintable(error));
    const auto page = doc.image(0);
    const auto excerpt = doc.pageExcerpt(0);
    require(excerpt.contains("Transcript") && excerpt.contains("Description")
                    && !excerpt.contains("Hidden"),
            "Object fallback text must be visible only for unsupported content");
    require(doc.showSpineItems(0, 0) && doc.pageExcerpt(0) == excerpt && doc.image(0) == page,
            "Object fallback changed in the chapter window");

    files["OEBPS/c1.xhtml"].replace("data='a.tif' type='image/tiff'",
                                    "data='colors.png' type='image/png'");
    kobalt::EngineDocument direct(kobalt::test::readerFonts());
    require(direct.openResources(kobalt::test::memoryResources(files),
                                 kobalt::test::resourceSizes(files), QSize(800, 1000), {}, &error),
            qPrintable(error));
    require(direct.image(0) == page, "The original object type hid the manifest fallback image");
}

// Checks that page excerpts keep the last line of each page and leave out the next page's first line.
void pageExcerptsKeepTheirLastLine()
{
    QByteArray words;
    for (int i = 1; i <= 120; ++i) {
        words += "w" + QByteArray::number(i) + " ";
    }
    kobalt::EngineDocument doc(kobalt::test::readerFonts());
    open(doc, "<p>" + words.trimmed() + "</p>", {}, {}, QSize(400, 300), false, true);
    require(doc.pages() >= 4, "Excerpt fixture did not span several pages");
    int expected = 1;
    for (int page = 0; page + 1 < doc.pages(); ++page) {
        const auto excerpt = doc.pageExcerpt(page);
        std::printf("Excerpt %d: %s\n", page, qPrintable(excerpt));
        require(excerpt.size() < 200, "Page excerpt is too long to compare whole pages");
        require(!excerpt.contains("Next chapter"), "Page excerpt took the next chapter");
        for (const auto &word : excerpt.split(' ', Qt::SkipEmptyParts)) {
            require(word == "w" + QString::number(expected),
                    qPrintable(QString("Page %1 excerpt has %2 where w%3 belongs")
                                       .arg(page)
                                       .arg(word)
                                       .arg(expected)));
            ++expected;
        }
    }
    require(expected == 121, "Page excerpts left out the last line of a page");
}

void hybridBodySize()
{
    using namespace kobalt;
    const QByteArray paragraph =
            "<p>A morning walk along the river takes us past the old bridge and into the woods.</p>";
    const QJsonObject settings{ { "normalize_body_font_size", true }, { "font_pixels", 36 } };
    const QSize viewport(600, 800);
    const QByteArray style = "p{font-size:1.5em}";
    const appearance::Patch edit(QJsonObject{ { "font_pixels", 40 } });
    // Resolve a native chapter before grouping. An unreadable neighbour
    // must not lose the chapter, but cancellation must stop the opening.
    {
        test::EpubPackage package;
        package.spine = { "front.xhtml", "target.xhtml", "next.xhtml" };
        const auto files = test::epub(
                { { "front.xhtml", "<html><body><p>Preface</p></body></html>" },
                  { "target.xhtml", "<html><body><p>Bridge</p></body></html>" },
                  { "next.xhtml", "<html><body>" + paragraph.repeated(20) + "</body></html>" } },
                package);
        setChapterModeOverride(2);
        for (const QByteArray mode : { "group", "explicit", "retry", "cancel" }) {
            int neighbours = 0;
            auto cancelled = std::make_shared<std::atomic_bool>(false);
            auto resources = std::make_shared<ResourceCache>(
                    files.keys(),
                    [&](const QString &name, const ResourceCache::Sink &sink, QString *error) {
                        if (name == "next.xhtml") {
                            ++neighbours;
                            if (mode == "cancel")
                                cancelled->store(true);
                            if (mode == "retry" || mode == "cancel") {
                                if (error)
                                    *error = "Unreadable neighbour";
                                return false;
                            }
                        }
                        const auto content = files.value(name);
                        return sink(content.constData(), content.size());
                    },
                    cancelled);
            EngineDocument reader(test::readerFonts());
            reader.deferOpeningScans = true;
            auto initial = settings;
            initial["initial_chapter_path"] = "target.xhtml";
            if (mode == "explicit")
                initial["koblaze_first_spine_item"] = 1;
            QString error;
            const bool opened = reader.openResources(resources, test::resourceSizes(files),
                                                     viewport, initial, &error, {}, nullptr, {}, {},
                                                     [&] { return cancelled->load(); });
            require((neighbours > 0) == (mode != "explicit"), "Wrong opening window");
            require(mode == "cancel" ? !opened : opened && reader.pageExcerpt(0).contains("Bridge"),
                    "The opening lost its target or ignored cancellation");
        }
        setChapterModeOverride(-1);
    }
    // One opening is too short to measure. The other has enough text but
    // uses a different size from the main chapter.
    for (int count : { 6, 25 }) {
        const auto first = paragraph.repeated(count);
        const auto body = paragraph.repeated(80);
        auto spaced = settings;
        spaced["column_spacing_percent"] = 150;
        EngineDocument reader(test::readerFonts()), whole(test::readerFonts());
        setChapterModeOverride(2);
        open(reader, body, style, spaced, viewport, true, false, first);
        setChapterModeOverride(0);
        open(whole, body, style, spaced, viewport, true, false, first);
        setChapterModeOverride(-1);
        require(reader.partOfBook() && reader.image(0) == whole.image(0),
                "Hybrid opened at the wrong body size");
        EngineDocument preview(test::readerFonts());
        QString error;
        require(preview.openPreview(reader, viewport, &error, edit), qPrintable(error));
        require(reader.applyAppearance(edit) && whole.applyAppearance(edit), "Cannot resize text");
        const auto expected = whole.image(0);
        require(preview.image(0) == expected && reader.image(0) == expected,
                "The preview and chapter must use the reading size");
        require(reader.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Cannot paginate the styled book");
        reader.prepareFullDocumentTurn();
        bool continues = false;
        reader.preparedSpreadTurn(1, &continues);
        require(continues && reader.setChapterMode(false, {}, {}) && reader.image(0) == expected
                        && reader.image(1) == whole.image(1),
                "Adopting the whole book changed the body size");
        // After adoption, Apply switches back to a single chapter with
        // the complete appearance, while the preview edits just one field.
        const QJsonObject change = count == 6
                ? QJsonObject{ { "font_pixels", 42 } }
                : QJsonObject{ { "font_face", test::alternateReadingFace() } };
        EngineDocument after(test::readerFonts());
        const appearance::Patch patch(change);
        require(after.openPreview(reader, viewport, &error, patch), qPrintable(error));
        if (count == 6)
            require(reader.settingsState()["column_spacing"].toInt() == 60
                            && after.settingsState()["column_spacing"].toInt() == 63,
                    "The preview did not recalculate the percentage column gap");
        require(whole.applyAppearance(patch)
                        && reader.setChapterMode(true, appearance::Patch(after.settingsState()),
                                                 viewport),
                "Cannot edit the adopted book");
        require(after.image(0) == whole.image(0) && reader.image(0) == whole.image(0),
                "Applying the preview lost the whole book's body size");
    }

    // No size dominates the group. A preview of the first section alone
    // must not normalize it or change the reader's decision.
    {
        const auto text = paragraph.repeated(20);
        EngineDocument reader(test::readerFonts()), preview(test::readerFonts());
        setChapterModeOverride(2);
        open(reader, text + "<div style='font-size:0.8em'>" + text + "</div>", {}, settings,
             viewport, true, false, "<div style='font-size:1.5em'>" + text + "</div>");
        setChapterModeOverride(-1);
        const auto original = reader.image(0);
        QString error;
        require(preview.openPreview(reader, viewport, &error), qPrintable(error));
        require(preview.image(0) == original && reader.applyAppearance(edit)
                        && reader.applyAppearance(appearance::Patch(settings))
                        && reader.image(0) == original,
                "A section preview imposed its own scale on mixed-size prose");
    }

    // The main chapter exceeds the opening window. Switch at its first
    // page, never in the middle of the differently sized preface.
    const auto body = paragraph.repeated(500);
    {
        auto hidden = settings;
        hidden["hide_nonlinear_fragments"] = true;
        const auto chapter =
                QByteArray("<aside xmlns:epub='http://www.idpf.org/2007/ops' epub:type='footnote'>"
                           "<p id='note'>Rivernote explains the bridge.</p></aside>"
                           "<p>Riverchapter begins by the bridge.</p>")
                + body;
        const auto preface =
                paragraph.repeated(24) + "<p>See <a href='page.xhtml#note'>the river note</a>.</p>";
        setChapterModeOverride(2);
        EngineDocument reader(test::readerFonts());
        open(reader, chapter, style, hidden, viewport, true, false, preface);
        require(reader.partOfBook() && reader.pages() > 1
                        && reader.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && reader.go(reader.pages() - 1),
                "Reach the last preface page before switching layouts");
        bool swap = false;
        const int next = reader.preparedSpreadTurn(1, &swap);
        require(swap && next > 0 && reader.setChapterMode(false, {}, {}),
                "Adopt the prepared layout at the chapter boundary");
        int note = -1, prose = -1;
        for (int p = 0; p < reader.pages() && prose < 0; ++p) {
            const auto words = reader.pageExcerpt(p);
            if (words.contains("Rivernote"))
                note = p;
            if (words.contains("Riverchapter"))
                prose = p;
        }
        require(note > 0 && prose > note && reader.turnTarget(note - 1, 1) == prose,
                "The whole-book turn must skip the leading note");
        require(next == prose, "Hybrid turn opened a hidden footnote");
        setChapterModeOverride(-1);
    }

    const auto checkReplacement = [&](EngineDocument &reopened, EngineDocument &whole) {
        const auto record = reopened.state().value("whole_body_font");
        const QSize resized(620, 820);
        require(whole.applyAppearance(edit, resized) && reopened.setChapterMode(true, edit, resized)
                        && reopened.image(0) == whole.image(0)
                        && reopened.state().value("whole_body_font") == record,
                "A fast font edit lost the restored body size");
        require(reopened.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && reopened.prepareMatchingSpread()
                        && reopened.setChapterMode(false, {}, {})
                        && reopened.image(0) == whole.image(0)
                        && reopened.state().value("whole_body_font") == record,
                "The background layout lost the restored body size");
    };

    {
        const QByteArray css =
                "p{font-size:0.75em}@media (orientation: landscape){p{font-size:1.5em}}";
        const QSize landscape(viewport.height(), viewport.width());
        EngineDocument portrait(test::readerFonts()), reopened(test::readerFonts()),
                fresh(test::readerFonts());
        for (auto *model : { &portrait, &reopened })
            model->setDocumentCache({}, QByteArray(64, 'v'), "viewport", 0);
        setChapterModeOverride(0);
        open(portrait, body, css, settings, viewport);
        const auto saved = portrait.state();
        open(fresh, body, css, settings, landscape);
        open(reopened, body, css, saved, landscape);
        require(reopened.image(0) == fresh.image(0) && !saved.contains("whole_body_font")
                        && !reopened.state().contains("whole_body_font"),
                "Reused a viewport-dependent body size on reopen");
        setChapterModeOverride(2);
        require(portrait.setChapterMode(true, {}, landscape) && portrait.image(0) == fresh.image(0),
                "Reused a viewport-dependent body size after rotation");
        require(portrait.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && portrait.prepareMatchingSpread()
                        && portrait.setChapterMode(false, {}, {})
                        && portrait.image(0) == fresh.image(0),
                "The background layout retained the portrait size");
        setChapterModeOverride(-1);
    }

    // A mixed book can deliberately retain publisher sizing even when a
    // standalone preface would qualify for normalization.
    {
        const auto text = paragraph.repeated(500);
        const auto mixed = text + "<div style='font-size:0.8em'>" + text + "</div>";
        const auto preface = "<div style='font-size:1.5em'>" + text + "</div>";
        EngineDocument whole(test::readerFonts()), reopened(test::readerFonts());
        for (auto *model : { &whole, &reopened })
            model->setDocumentCache({}, QByteArray(64, 'm'), "mixed", 0);
        setChapterModeOverride(0);
        open(whole, mixed, {}, settings, viewport, true, false, preface);
        const auto saved = whole.state();
        require(saved.value("whole_body_font").toObject().value("urem256").toInt(-1) == 0,
                "No dominant size must be an explicit decision");
        setChapterModeOverride(2);
        open(reopened, mixed, {}, saved, viewport, true, false, preface);
        require(reopened.image(0) == whole.image(0),
                "A chapter overrode the publisher sizing on reopen");
        checkReplacement(reopened, whole);
        setChapterModeOverride(-1);
    }

    // A cold preface has a different dominant size. After background
    // pagination, reopen it with only the checkpoint, without a parsed cache.
    {
        const auto preface = paragraph.repeated(25);
        const QByteArray fingerprint(64, 'b');
        EngineDocument reader(test::readerFonts());
        reader.setDocumentCache({}, fingerprint, "body-size", 0);
        setChapterModeOverride(2);
        open(reader, body, style, settings, viewport, true, false, preface);
        const auto provisional = reader.image(0);
        require(!reader.state().contains("whole_body_font"), "Saved a chapter as the whole book");
        require(reader.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Cannot measure the whole book");
        const auto saved = reader.state();
        const auto record = saved.value("whole_body_font").toObject();
        require(record.value("urem256").toInt() == 384, "Missing whole-book scale");
        require(reader.image(0) == provisional, "Changed the current page after measuring");
        EngineDocument whole(test::readerFonts());
        setChapterModeOverride(0);
        open(whole, body, style, settings, viewport, true, false, preface);
        const auto expected = whole.image(0);
        require(expected != provisional, "The preface must differ from the main text");
        setChapterModeOverride(2);
        for (const auto &kind : { "same", "other", "css", "invalid", "off" }) {
            EngineDocument reopened(test::readerFonts());
            const QByteArray change(kind);
            reopened.setDocumentCache({}, change == "other" ? QByteArray(64, 'c') : fingerprint,
                                      "body-size", 0);
            auto checkpoint = saved;
            if (change == "css")
                reopened.setUserStyleSheet("h6 { color: black; }");
            if (change == "invalid") {
                auto invalid = record;
                invalid["urem256"] = 513;
                checkpoint["whole_body_font"] = invalid;
            }
            if (change == "off")
                checkpoint["normalize_body_font_size"] = false;
            open(reopened, body, style, checkpoint, viewport, true, false, preface);
            require(reopened.partOfBook()
                            && reopened.image(0) == (change == "same" ? expected : provisional),
                    kind);
            require(reopened.state().contains("whole_body_font") == (change == "same"),
                    "Unexpected whole-book measurement on reopen");
            if (change == "same")
                checkReplacement(reopened, whole);
        }
        setChapterModeOverride(-1);
    }

    for (const auto &[columns, pixels] :
         { std::pair{ 1, 32 }, std::pair{ 1, 36 }, std::pair{ 2, 36 } }) {
        QTemporaryDir cache;
        require(cache.isValid(), "Cannot create a parsed book cache");
        auto sized = settings;
        sized["font_pixels"] = pixels;
        sized["columns"] = columns;
        sized["chapter_starts_spread"] = true;
        EngineDocument whole(test::readerFonts()), plain(test::readerFonts());
        setChapterModeOverride(0);
        open(whole, body, style, sized, viewport);
        // At 1.5em the nearest integer roots for 32 draw 31 or 33 pixels.
        // Blaze chooses the smaller root on a tie. 36 is exact.
        auto reference = sized;
        reference["font_pixels"] = pixels == 32 ? 31 : 36;
        open(plain, body, {}, reference, viewport);
        require(whole.image(0) == plain.image(0), "Unexpected rounding of the main text");
        setChapterModeOverride(2);
        for (bool warm : { false, true }) {
            EngineDocument reader(test::readerFonts());
            reader.setDocumentCache(cache.path(), QByteArray(64, 'a'), "font-size", 1024 * 1024);
            open(reader, body, style, sized, viewport, true, false, paragraph.repeated(25));
            require(reader.partOfBook() && reader.pages() > 1, "Missing preface pages");
            require(reader.prepareFullDocument({}) == Engine::FullDocument::Ready,
                    "Cannot prepare the long chapter");
            bool continues = true;
            reader.preparedSpreadTurn(1, &continues);
            require(!continues && !reader.prepareMatchingSpread(),
                    "Reflowed the preface on a turn");
            require(reader.go(reader.pages() - 1), "Cannot reach the end of the preface");
            const int next = reader.preparedSpreadTurn(1, &continues);
            require(continues && next > 0, "Missing first page of main text");
            require(reader.setChapterMode(false, {}, {}) && reader.go(next),
                    "Cannot adopt main text");
            require(reader.image(next) == whole.image(0),
                    "The main text did not start at the requested size");
            require(reader.openedFromCache() == warm, "Unexpected parsed book cache status");
            if (!warm)
                require(reader.saveDocumentCache(), "Cannot save the styled book");
        }
    }
    setChapterModeOverride(-1);
}

// Normalize body text size draws the body text at the reading size, whatever
// size the publisher gives it, and keeps other text in proportion: a book
// whose body is 80% of the root, and a book with fixed px sizes, look the same
// as a book whose body text is at 100%.
void bodyTextKeepsTheReadingSize()
{
    QByteArray body = "<h1>Chapter One</h1>";
    for (int i = 0; i < 16; ++i)
        body += "<p>The quick brown fox jumps over the lazy dog while the reader turns the page "
                "and the body text stays at the size the reader chose in the Text panel.</p>";
    const QJsonObject on{ { "normalize_body_font_size", true } };
    const QJsonObject off{ { "normalize_body_font_size", false } };
    kobalt::EngineDocument reference(kobalt::test::readerFonts());
    open(reference, body, {}, on);
    const auto expected = reference.image(0);
    require(!ink(expected).isEmpty(), "The body text reference drew nothing");
    {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, "body{font-size:0.8em}", off);
        require(doc.image(0) != expected, "A body at 80% already had the reading size");
        // Turning the rule on lays the open book out again at the reading size.
        require(doc.applyAppearance(kobalt::appearance::Patch(on)) && doc.image(0) == expected,
                "Turning on the rule did not give the body text the reading size");
        require(doc.applyAppearance(kobalt::appearance::Patch(off)) && doc.image(0) != expected,
                "Turning off the rule kept the body text at the reading size");
    }
    {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, "p{font-size:12px}h1{font-size:24px}", on);
        require(doc.image(0) == expected,
                "Fixed px sizes did not follow the reading size in proportion");
    }
    const QByteArray paragraphs = body.mid(body.indexOf("<p>"));
    {
        kobalt::EngineDocument plain(kobalt::test::readerFonts());
        plain.setUserStyleSheet("p { font-size:1.5em !important; }");
        open(plain, paragraphs, {}, on);
        kobalt::EngineDocument marked(kobalt::test::readerFonts());
        marked.setUserStyleSheet("p[data-kobalt-paragraph=\"1\"] { font-size:1.5em !important; }");
        open(marked, paragraphs, {}, on);
        require(marked.image(0) == plain.image(0),
                "Body size ignored a user style that selects marked paragraphs");
    }
    // Nested em sizes, such as 0.9em on the body and again on paragraphs,
    // must not round to a pixel at each level: at every reading size, the
    // body text matches a book whose body text is at 100%.
    for (int pixels = 20; pixels <= 60; pixels += 3) {
        auto sized = on;
        sized["font_pixels"] = pixels;
        kobalt::EngineDocument plain(kobalt::test::readerFonts());
        open(plain, paragraphs, {}, sized);
        kobalt::EngineDocument nested(kobalt::test::readerFonts());
        open(nested, paragraphs, "body{font-size:0.9em}p{font-size:0.9em}", sized);
        if (nested.image(0) != plain.image(0))
            std::printf("nested em sizes at %d px differ from the plain book\n", pixels);
        require(nested.image(0) == plain.image(0),
                "Nested em sizes did not give the body text the reading size");
        // rem follows a font size on the html element, not the default font.
        kobalt::EngineDocument rem(kobalt::test::readerFonts());
        open(rem, paragraphs, "html{font-size:62.5%}p{font-size:1.4rem}", sized);
        if (rem.image(0) != plain.image(0))
            std::printf("rem sizes at %d px differ from the plain book\n", pixels);
        require(rem.image(0) == plain.image(0),
                "rem sizes under a sized html element did not give the reading size");
    }
    // The first size leads by over a thousand characters before a second
    // size appears. A late tie must still pick the smaller size.
    {
        const auto first = paragraphs + paragraphs;
        const auto second = QByteArray(first).replace("<p>", "<p class='small'>");
        const auto css = "p{font-size:1.25em}p.small{font-size:1em}";
        kobalt::EngineDocument large(kobalt::test::readerFonts());
        open(large, first, css, off);
        kobalt::EngineDocument normal(kobalt::test::readerFonts());
        open(normal, first, {}, off);
        require(large.image(0) != normal.image(0), "Body size fixtures look the same");
        kobalt::EngineDocument tied(kobalt::test::readerFonts());
        open(tied, first + second, css, on);
        require(tied.image(0) == large.image(0), "A late tie ignored the smaller body size");
        kobalt::EngineDocument ahead(kobalt::test::readerFonts());
        open(ahead, first + "<p>x</p>" + second, css, on);
        require(ahead.image(0) == normal.image(0),
                "A one-character majority did not scale the body");
        kobalt::EngineDocument note(kobalt::test::readerFonts());
        open(note, first + "<div class='koboSpan footnote'>" + second + "</div>", css, on);
        require(note.image(0) == normal.image(0), "A KePub marker hid a footnote class");
        for (const QByteArray classes :
             { "body  EnDNoTe", "_idFootnote", "_idFootnotes", "été FOOTNOTE" }) {
            kobalt::EngineDocument markedNote(kobalt::test::readerFonts());
            open(markedNote, first + "<div class='" + classes + "'>" + second + "</div>", css, on);
            require(markedNote.image(0) == normal.image(0), "Note text changed the body size");
        }
        for (const QByteArray classes : { "ordinary", "noteworthy", "footnoted" }) {
            kobalt::EngineDocument prose(kobalt::test::readerFonts());
            open(prose, first + "<div class='" + classes + "'>" + second + "</div>", css, on);
            require(prose.image(0) == large.image(0), "A prose class excluded body text");
        }
        kobalt::EngineDocument semantic(kobalt::test::readerFonts());
        open(semantic, first + "<div class='koboSpan' role='doc-footnote'>" + second + "</div>",
             css, on);
        require(semantic.image(0) == normal.image(0), "A KePub marker hid a footnote role");
    }
    {
        const auto measure = [&](const QByteArray &html, const QByteArray &css = {}) {
            kobalt::EngineDocument doc(kobalt::test::readerFonts());
            doc.setDocumentCache({}, QByteArray(64, 's'), "ordinary-prose", 0);
            open(doc, html, css, on);
            return doc.state().value("whole_body_font").toObject().value("urem256").toInt(-1);
        };
        const auto ordinary = QByteArray("<p>Walking beside the river.</p>").repeated(60);
        const auto large = QByteArray("<p>Quotation from another work.</p>").repeated(140);
        const auto special = "<blockquote>" + large + "</blockquote><ul><li>" + large
                + "</li></ul><epigraph>" + large + "</epigraph><div class='epigraph'>" + large
                + "</div>";
        require(measure(ordinary + special,
                        "p{font-size:0.75em}blockquote p,li p,epigraph p,.epigraph p{font-size:1.5em}")
                        == 192,
                "A list, quotation or epigraph set the body size");
        const auto han = QStringLiteral("漢").repeated(501).toUtf8();
        const auto spaces = QStringLiteral("　").repeated(700).toUtf8();
        const auto mixed = "<div><span style='font-size:1.5em'><em style='font-size:0.5em'>" + han
                + spaces + "</em></span>" + QByteArray(502, 'x') + "</div>";
        require(measure(mixed) == 256, "Count inline characters, not UTF-8 bytes or spaces");
        require(measure(mixed + "<div style='font-size:0.75em'>x</div>") == 192,
                "Text-only divs lost the smaller nested size on a tie");
        require(measure(ordinary + "<div style='font-size:4vw'>" + large + "</div>",
                        "p{font-size:inherit}")
                        == -1,
                "A viewport-dependent size survived in the checkpoint");
    }
    // Too little paragraph text gives no body size, so nothing scales, fixed
    // sizes included.
    for (const QByteArray css : { "body{font-size:0.8em}", "p{font-size:12px}" }) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, "<p>Short.</p>", css, on);
        kobalt::EngineDocument plain(kobalt::test::readerFonts());
        open(plain, "<p>Short.</p>", css);
        require(doc.image(0) == plain.image(0), "A page with almost no text changed its size");
    }
}

// A margin or padding that does not fit at the bottom of a page makes a page
// of its own. Here a keep-together group is taller than a page, so its lines
// are placed one by one: the margin after the first paragraph, and the bottom
// padding of a box, each fill a new page alone. CSS keeps such a page, and so
// does the default. The book normalization rule leaves it out.
void noBlankPagesFromWhitespace()
{
    const QJsonObject skip{ { "normalize_blank_pages", true } };
    {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, "<p class='kicker'>Kicker</p><h1>Title</h1><p>Text after the title.</p>",
             ".kicker{margin-bottom:270px}h1{page-break-before:avoid;font-size:2em}", {},
             QSize(600, 300));
        const auto blankPages = [&doc] {
            int blank = 0;
            for (int page = 0; page < doc.pages(); ++page)
                blank += ink(doc.image(page)).isEmpty();
            return blank;
        };
        const int pages = doc.pages();
        require(blankPages() > 0,
                "Without the normalization rule, a page of only a margin went missing");
        // Turning the rule on and off lays the open book out again.
        require(doc.applyAppearance(kobalt::appearance::Patch(skip)) && doc.pages() < pages
                        && blankPages() == 0,
                "Turning on the normalization rule kept the page of only a margin");
        require(doc.applyAppearance(kobalt::appearance::Patch(
                        QJsonObject{ { "normalize_blank_pages", false } }))
                        && doc.pages() == pages && blankPages() > 0,
                "Turning off the normalization rule did not bring back the page");
    }
    const auto check = [&skip](const QByteArray &body, const QByteArray &css, const char *what) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, css, skip, QSize(600, 300));
        require(doc.pages() >= 2, "The whitespace fixture did not span pages");
        for (int page = 0; page < doc.pages(); ++page) {
            const bool blank = ink(doc.image(page)).isEmpty();
            const int found = doc.pagesOf({ doc.pageStart(page) }).value(0, -2);
            if (blank || found != page)
                std::printf("%s: page %d of %d blank %d, its start resolves to page %d\n", what,
                            page + 1, doc.pages(), blank, found + 1);
            require(!blank && found == page, what);
        }
    };
    check("<p class='kicker'>Kicker</p><h1>Title</h1><p>Text after the title.</p>",
          ".kicker{margin-bottom:270px}h1{page-break-before:avoid;font-size:2em}",
          "A margin before a heading made a blank page");
    check("<div class='box'><p>First line.</p><p class='last'>Last line.</p></div><p>After.</p>",
          ".box{padding-bottom:270px}.last{page-break-after:avoid}",
          "Bottom padding made a blank page");

    // Padding that a border or a background paints is not blank: its page stays.
    const auto pages = [&skip](const QByteArray &css) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc,
             "<div class='box'><p>First line.</p><p class='last'>Last line.</p></div><p>After.</p>",
             ".last{page-break-after:avoid}" + css, skip, QSize(600, 300));
        return doc.pages();
    };
    const int blank = pages(".box{padding-bottom:270px}");
    require(pages(".box{padding-bottom:270px;background:#ccc}") > blank,
            "Padding painted by a background lost its page");
    require(pages(".box{padding-bottom:270px;border-left:2px solid}") > blank,
            "Padding painted by a side border lost its page");
    kobalt::EngineDocument space(kobalt::test::readerFonts());
    open(space, "<div style='padding-bottom:3em'></div>", {}, {}, QSize(600, 300));
    require(space.pages() == 1, "A document of only padding lost its page");
}

// Line spacing can make a line taller than the page, for example 300% at
// the largest text size on a phone in landscape. The line must still fit
// on one page with its text whole, not be cut across two pages.
void tallLinesFitOnAPage()
{
    kobalt::EngineDocument doc(kobalt::test::readerFonts());
    open(doc, "<p>One two three four five six seven eight nine ten.</p>", "p{font-size:1.5em}",
         QJsonObject{ { "line_spacing", 300 },
                      { "line_spacing_version", 1 },
                      { "top_margin_pixels", 10 },
                      { "bottom_margin_pixels", 10 } },
         QSize(300, 120));
    require(doc.pages() >= 2, "The tall-line fixture did not span pages");
    for (int page = 0; page < doc.pages(); ++page) {
        const auto image = doc.image(page);
        const auto bounds = ink(image);
        const int found = doc.pagesOf({ doc.pageStart(page) }).value(0, -2);
        // A cut line touches the edge of the text area, inside the margins.
        const bool cut =
                bounds.isEmpty() || bounds.top() <= 10 || bounds.bottom() >= image.height() - 11;
        if (cut || found != page)
            std::printf("tall line: page %d of %d ink %d..%d of %d, start resolves to page %d\n",
                        page + 1, doc.pages(), bounds.top(), bounds.bottom(), image.height(),
                        found + 1);
        require(!cut && found == page, "A line taller than the page was cut across pages");
    }

    // The marker of a list item is formatted on its own. It must stay on
    // the baseline of the item's first line.
    kobalt::EngineDocument list(kobalt::test::readerFonts());
    open(list, "<ol><li>One two three four five</li></ol>",
         "ol{margin:0 0 0 80px;padding:0}li{font-size:1.5em}",
         QJsonObject{ { "line_spacing", 300 },
                      { "line_spacing_version", 1 },
                      { "top_margin_pixels", 10 },
                      { "bottom_margin_pixels", 10 } },
         QSize(300, 120));
    const auto image = list.image(0);
    const auto all = ink(image);
    require(!all.isEmpty(), "The list item has no ink");
    // The marker is the first group of columns with ink, before a gap.
    int markerEnd = all.left();
    for (int gap = 0; markerEnd <= all.right() && gap < 8; ++markerEnd) {
        bool column = false;
        for (int y = 0; y < image.height() && !column; ++y)
            column = image.pixelColor(markerEnd, y).red() < 80;
        gap = column ? 0 : gap + 1;
    }
    const auto marker = ink(image.copy(0, 0, markerEnd - 8, image.height()));
    const auto text = ink(image.copy(markerEnd, 0, image.width() - markerEnd, image.height()));
    std::printf("list marker ink %d..%d, text ink %d..%d\n", marker.top(), marker.bottom(),
                text.top(), text.bottom());
    require(!marker.isEmpty() && !text.isEmpty() && qAbs(marker.bottom() - text.bottom()) <= 2,
            "A list marker left the baseline of a tall first line");
}

// Polish repeats a hyphen at a line break. A hyphen on a line by itself must
// still advance to the next letter, even when it barely fits the first line.
void hyphenAlone()
{
    kobalt::readingPpi.store(96);
    const auto render = [](const QByteArray &lang, const QByteArray &text = "-WWW",
                           const QByteArray &indent = "790px") {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, "<p lang='" + lang + "'>" + text + "</p>", "p{text-indent:" + indent + "}");
        return doc.image(0);
    };
    const auto english = render("en");
    require(ink(english).width() > 750, "The hyphen and the letters must be on separate lines");
    require(render("pl") == english, "A lone hyphen must not repeat on the next line");
    require(render("pl", "A-WWW", "755px") != render("en", "A-WWW", "755px"),
            "Polish must still repeat the hyphen after a letter");
}

// In a box narrower than one letter, every letter gets a line of its own.
// The space between two words must not get one too: a line of only a space
// shows blank and has no position of its own.
void noLineOfOnlyASpace()
{
    kobalt::EngineDocument doc(kobalt::test::readerFonts());
    open(doc, "<div class='narrow'><h1>Type Tester</h1></div>",
         ".narrow{font-size:3.75em;padding:0 1.5em}"
         "h1{font-size:2.7em;font-weight:bold;line-height:1.02;margin:0}",
         {}, QSize(504, 752));
    require(doc.pages() >= 4, "The narrow fixture did not put letters on pages of their own");
    for (int page = 0; page < doc.pages(); ++page) {
        const bool blank = ink(doc.image(page)).isEmpty();
        const auto start = doc.pageStart(page);
        const int found = doc.pagesOf({ start }).value(0, -2);
        if (blank || found != page)
            std::printf("narrow box: page %d of %d blank %d, start '%s' resolves to page %d\n",
                        page + 1, doc.pages(), blank, qPrintable(start), found + 1);
        require(!blank && found == page, "A space at a forced line break got a page of its own");
    }
}

} // namespace

// A book can set its page margins on a block that holds the whole chapter.
// The wrapper rule clears that block's side margins, and only that block's.
void wrapperMargins()
{
    kobalt::readingPpi.store(96);
    const QByteArray css = ".w{margin:0 40px;padding:100px 120px}";
    const QByteArray wrapped = "\n<div class='w'><p>Wrapped text</p></div>\n";
    const auto left = [&css](const QByteArray &body, const QJsonObject &rules) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc, body, css, rules);
        return ink(doc.image(0));
    };
    const QJsonObject on{ { "normalize_wrapper_margins", true } };
    require(left(wrapped, {}).left() >= 150, "The wrapper lost its margins by default");
    const auto cleared = left(wrapped, on);
    require(cleared.left() < 20, "The wrapper rule kept the side margins");
    require(cleared.top() >= 90, "The wrapper rule removed the top padding");
    require(left(wrapped + wrapped, on).left() >= 150,
            "The wrapper rule cleared a block that is not the only one");
    require(left(wrapped,
                 { { "normalize_wrapper_margins", true }, { "normalize_page_margins", false } })
                            .left()
                    >= 150,
            "The wrapper rule worked without Kobalt page margins");

    // Right-aligned text exposes retained right padding or width constraints.
    const QByteArray rightAligned = "<p style='text-align:right'>Wrapped text</p>";
    auto publisherAlignment = on;
    publisherAlignment["text_alignment"] = "publisher";
    for (const auto *constraint : { "width:180px", "max-width:180px", "min-width:1200px" }) {
        kobalt::EngineDocument constrained(kobalt::test::readerFonts());
        open(constrained, "<div class='w'>" + rightAligned + "</div>",
             css + ".w{" + constraint + "}", publisherAlignment);
        const auto bounds = ink(constrained.image(0));
        require(bounds.isValid() && bounds.right() >= 780, constraint);
    }

    kobalt::EngineDocument toggled(kobalt::test::readerFonts());
    open(toggled, wrapped, css);
    require(toggled.applyAppearance(kobalt::appearance::Patch(on)),
            "Cannot turn on the wrapper rule");
    require(toggled.state().value("normalize_wrapper_margins").toBool()
                    && ink(toggled.image(0)).left() < 20,
            "Turning on the wrapper rule did not lay out the page again");
}

void hangingCellIndent()
{
    for (int mode : { 0, 1 }) {
        kobalt::setChapterModeOverride(mode);
        const auto render = [](bool block) {
            kobalt::EngineDocument doc(kobalt::test::readerFonts());
            const QByteArray title = "The Education of the Young and the Duties of a Citizen in "
                                     "Times of Peace and War";
            const auto cell = block ? "<td><div class='title'>" + title + "</div></td>"
                                    : "<td class='title'>" + title + "</td>";
            open(doc, "<table><tr>" + cell + "<td>45</td></tr></table>",
                 "table{width:100%;border-collapse:collapse}td{padding:0}"
                 ".title{text-align:left;padding-left:2em;text-indent:-2em}");
            return doc.image(0);
        };
        const auto reference = render(true);
        require(ink(reference).height() > 40, "Contents title did not wrap");
        require(render(false) == reference, "Hanging cell title lost its indent");
        kobalt::setChapterModeOverride(-1);
    }
}

void collapsedTableRules()
{
    const auto render = [](const QByteArray &rules) {
        kobalt::EngineDocument doc(kobalt::test::readerFonts());
        open(doc,
             "<table><colgroup><col class='time'/><col/></colgroup>"
             "<tr class='head'><td class='first'>Time</td><td>Train</td></tr>"
             "<tr class='next'><td class='first'>Noon</td><td>Local</td></tr></table>",
             "table{border-collapse:collapse;width:100%}td{padding:8px}" + rules);
        return doc.image(0);
    };
    const auto plain = render({});
    const auto row = render(".head td{border-bottom:1px solid black}");
    const auto column = render("td.first{border-right:3px solid black}");
    require(row != plain && column != plain && row != column, "Missing cell border controls");
    require(render("tr.head{border-bottom:1px solid black}") == row
                    && render("tr.next{border-top:1px solid black}") == row,
            "Missing collapsed row separator");
    require(render("col.time{border-right:3px solid black}") == column
                    && render("col.time+col{border-left:3px solid black}") == column,
            "Missing collapsed column separator");
    require(render("td.first{border-right:3px solid black}col.time{border-right:1px solid red}")
                    == column,
            "Column separator replaced a stronger cell border");
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    boldReadingFirstLine();
    hybridBodySize();
    reportedOpeningInitials();
    floatingInitialLineHeight();
    chapterOpeningInitial();
    nonFloatingInitials();
    bodyTextKeepsTheReadingSize();
    noBlankPagesFromWhitespace();
    tallLinesFitOnAPage();
    noLineOfOnlyASpace();
    hyphenAlone();
    hangingCellIndent();
    collapsedTableRules();
    wrapperMargins();
    objectFallbackText();
    pageExcerptsKeepTheirLastLine();
    inlineBoxAcrossPages();
    inlineVerseBreaks();
    longVerse();
    tallTableBreaks();
    staggeredTableColumns(false);
    staggeredTableColumns(true);
    flexRows();
    const QByteArray svg =
            "<svg xmlns='http://www.w3.org/2000/svg' width='100%' height='100%' viewBox='0 0 200 100' preserveAspectRatio='xMidYMid meet'><rect width='200' height='100' fill='red'/></svg>";
    for (int ppi : { 300, 212 }) {
        kobalt::readingPpi.store(ppi);
        kobalt::EngineDocument heading(kobalt::test::readerFonts());
        open(heading, "<h2>Chapter heading</h2>", "h2{margin:2em 0;font-size:1em}", {},
             QSize(800, 1000), true);
        require(heading.pages() == 2, "Heading lost its chapter break");
        const auto original = heading.image(1);
        const auto trimmed = ink(original);
        require(heading.state().value("reduce_chapter_spacing").toBool(),
                "Space saving is not on by default");
        require(heading.applyAppearance(
                        kobalt::appearance::Patch({ { "reduce_chapter_spacing", false } })),
                "Cannot preserve publisher spacing");
        require(heading.state().value("normalize_page_margins").toBool(),
                "Chapter spacing changed the margin rule");
        const auto preserved = ink(heading.image(1));
        std::printf("%d ppi heading top: trimmed=%d preserved=%d\n", ppi, trimmed.top(),
                    preserved.top());
        require(preserved.top() >= trimmed.top() + 60,
                "Forced break discarded publisher top margin");
        kobalt::EngineDocument preview(kobalt::test::readerFonts());
        QString error;
        require(preview.openPreview(heading, QSize(800, 1000), &error), qPrintable(error));
        require(!preview.state().value("reduce_chapter_spacing").toBool(),
                "Preview lost publisher spacing preference");
        require(heading.applyAppearance(
                        kobalt::appearance::Patch({ { "reduce_chapter_spacing", true } })),
                "Cannot restore space saving");
        require(heading.image(1) == original, "Spacing toggle did not restore original layout");

        QTemporaryDir cache;
        require(cache.isValid(), "Cannot create page layout cache");
        {
            kobalt::EngineDocument cached(kobalt::test::readerFonts());
            cached.setDocumentCache(cache.path(), "spacing-fixture", "page-layout-test", 4096);
            open(cached, "<h2>Chapter heading</h2>", "h2{margin:2em 0;font-size:1em}", {},
                 QSize(800, 1000), true);
            require(cached.saveDocumentCache(), "Cannot save trimmed layout cache");
        }
        {
            kobalt::EngineDocument cached(kobalt::test::readerFonts());
            cached.setDocumentCache(cache.path(), "spacing-fixture", "page-layout-test", 4096);
            open(cached, "<h2>Chapter heading</h2>", "h2{margin:2em 0;font-size:1em}",
                 { { "reduce_chapter_spacing", false } }, QSize(800, 1000), true);
            require(cached.openedFromCache(),
                    "Spacing fixture did not reopen from its document cache");
            require(ink(cached.image(1)).top() == preserved.top(),
                    "Document cache retained trimmed publisher margins");
        }

        kobalt::EngineDocument margins(kobalt::test::readerFonts());
        open(margins, "<p>Body margins</p>", "body{margin:20px;padding:10px}");
        const auto zero = ink(margins.image(0));
        require(margins.applyAppearance(
                        kobalt::appearance::Patch({ { "normalize_page_margins", false } })),
                "Cannot restore body margins");
        require(margins.state().value("reduce_chapter_spacing").toBool(),
                "Margin rule changed chapter spacing");
        const auto authored = ink(margins.image(0));
        require(authored.left() > zero.left() + 30 && authored.top() > zero.top() + 10,
                "Publisher body spacing was still overridden");

        for (const auto size : { QSize(800, 1000), QSize(1000, 800) }) {
            kobalt::EngineDocument image(kobalt::test::readerFonts());
            open(image, "<div>" + svg + "</div>", {}, {}, size, true);
            require(image.pages() == 2, "Full-page SVG changed chapter boundaries");
            const auto rect = ink(image.image(1), true);
            std::printf("SVG %dx%d: %d,%d %dx%d\n", size.width(), size.height(), rect.x(), rect.y(),
                        rect.width(), rect.height());
            require(!rect.isEmpty() && qAbs(rect.center().y() - size.height() / 2) < 20,
                    "Full-page SVG is not vertically centred");
            require(qAbs(rect.width() - 2 * rect.height()) < 5, "SVG aspect ratio changed");
            image.resize(QSize(size.height(), size.width()));
            const auto rotated = ink(image.image(1), true);
            require(qAbs(rotated.center().y() - size.width() / 2) < 20,
                    "SVG viewport did not update after rotation");

            for (bool avoid : { true, false }) {
                kobalt::EngineDocument verse(kobalt::test::readerFonts());
                open(verse,
                     "<div class='outer'><div class='inner'><p>First verse line.</p><p>Second verse line.</p></div></div>",
                     ".outer{display:table;width:100%;height:100%;position:fixed}.inner{display:table-cell;vertical-align:middle}",
                     { { "reduce_chapter_spacing", avoid } }, size, true, true);
                require(verse.pages() == 3, "Table did not start its own chapter page");
                require(!verse.pageExcerpt(0).contains("verse"),
                        "Table text leaked into previous chapter");
                require(verse.pageExcerpt(2).startsWith("Next chapter"),
                        "Table left a delayed break in the following chapter");
                const auto rect = ink(verse.image(1));
                std::printf("Verse %dx%d avoid=%d: y=%d height=%d\n", size.width(), size.height(),
                            avoid, rect.y(), rect.height());
                require(!rect.isEmpty() && qAbs(rect.center().y() - size.height() / 2) < 45,
                        "Full-page verse is not vertically centred");
            }
        }
        kobalt::EngineDocument stretched(kobalt::test::readerFonts());
        kobalt::EngineDocument styledImage(kobalt::test::readerFonts());
        open(styledImage,
             QByteArray(svg).replace("width='100%' height='100%'",
                                     "style='width:100%;height:100%'"));
        require(qAbs(ink(styledImage.image(0), true).center().y() - 500) < 20,
                "CSS percentage dimensions prevented full-page SVG alignment");
        open(stretched, QByteArray(svg).replace("xMidYMid meet", "none"));
        const auto stretch = ink(stretched.image(0), true);
        require(stretch.width() > 780 && stretch.height() > 950,
                "SVG preserveAspectRatio=none did not fill the page");
        kobalt::EngineDocument narrow(kobalt::test::readerFonts());
        open(narrow, QByteArray(svg).replace("width='100%'", "width='50%'"));
        require(ink(narrow.image(0), true).width() < 500,
                "Partial-width SVG became a full-page image");
        for (bool vertical : { false, true }) {
            kobalt::EngineDocument dedication(kobalt::test::readerFonts());
            open(dedication, "<table><tr><td>For Sylvia</td></tr></table>",
                 QByteArray(vertical ? "body{writing-mode:vertical-rl}" : "")
                         + "table{height:100%}td{vertical-align:middle}");
            require(dedication.pages() == 1, "Default full-page dedication overflowed");
            require(!ink(dedication.image(0)).isEmpty(), "Full-page dedication disappeared");
        }
        // A genuine second page at large type must still contain the same lines.
        const auto longBody = "<table><tr><td>"
                + QByteArray("For my family and friends. ").repeated(20) + "</td></tr></table>";
        kobalt::EngineDocument large(kobalt::test::readerFonts());
        kobalt::EngineDocument naturalLarge(kobalt::test::readerFonts());
        open(large, longBody, "table{height:100%}", { { "font_pixels", 56 } });
        open(naturalLarge, longBody, {}, { { "font_pixels", 56 } });
        require(large.pages() > 1 && paintedRows(large) == paintedRows(naturalLarge),
                "Full-page table lost lines at large type");
        for (bool bottom : { false, true }) {
            for (int spacing : { 0, 13 }) {
                const QByteArray body =
                        "<table><caption>Plate</caption><tr><td>Middle</td></tr></table>";
                const auto css = "table,td,caption{margin:0;padding:0;border:none}"
                                 "table{width:100%;border-collapse:separate;border-spacing:"
                        + QByteArray::number(spacing) + "px}caption{caption-side:"
                        + (bottom ? "bottom" : "top") + "}td{vertical-align:middle}";
                kobalt::EngineDocument plate(kobalt::test::readerFonts());
                kobalt::EngineDocument natural(kobalt::test::readerFonts());
                open(plate, body, css + "table{height:100%}");
                open(natural, body, css);
                require(plate.pages() == 1, "The caption or spacing overflowed a full-page table");
                require(paintedRows(plate) == paintedRows(natural)
                                && !ink(plate.image(0).copy(0, 400, 800, 200)).isEmpty()
                                && !ink(plate.image(0).copy(0, bottom ? 900 : 0, 800, 100))
                                            .isEmpty(),
                        "Full-page table lost its caption or centred text");
            }
        }
        kobalt::EngineDocument ordinaryTable(kobalt::test::readerFonts());
        open(ordinaryTable, "<table><tr><td>Ordinary table.</td></tr></table>", {}, {},
             QSize(800, 1000), true, true);
        require(ordinaryTable.pages() == 3, "Ordinary table lost its chapter boundaries");
        require(ink(ordinaryTable.image(1)).top() < 100,
                "Ordinary table became vertically centred");
        // A spine item that is not part of the linear reading order, such
        // as a contents page, has pages of its own. When it ended inside a
        // block that must stay whole, the engine broke the page twice before
        // the next chapter, with nothing between the breaks: the reader saw
        // an empty page there.
        kobalt::EngineDocument keptEnd(kobalt::test::readerFonts());
        open(keptEnd, "<section><h2>Prologue</h2><p>First paragraph.</p></section>", {}, {},
             QSize(800, 1000), true, false,
             "<div style='page-break-inside:avoid'><p>Contents.</p></div>", false);
        require(keptEnd.pages() == 2, "A kept block at the end of a chapter made an empty page");
        require(keptEnd.pageStart(0) != keptEnd.pageStart(1), "Two pages start at the same place");
        kobalt::EngineDocument inlineImage(kobalt::test::readerFonts());
        open(inlineImage, "<p>Before</p>" + svg + "<p>After</p>");
        require(inlineImage.pages() == 1, "Inline SVG became page-height");
        require(ink(inlineImage.image(0), true).top() < 200, "Inline SVG was vertically centred");
    }

    // Translucent backgrounds must round accurately by 255 rather than truncating by 256:
    // rgba(255,255,255,0.6) over white paper must stay pure white (255,255,255), not 254.
    {
        kobalt::readingPpi.store(96);
        kobalt::EngineDocument blend(kobalt::test::readerFonts());
        open(blend,
             "<div style='height:80px;background-color:rgba(255,255,255,0.6)'></div>"
             "<div style='height:80px;background-color:rgba(255,255,255,0)'></div>"
             "<div style='height:80px;background-color:rgba(255,255,255,1)'></div>"
             "<div style='height:80px;background-color:rgba(100,150,200,0.5)'></div>"
             "<div style='height:80px;background-color:rgb(200,100,50)'>"
             "<div style='height:80px;background-color:rgba(200,100,50,0.6)'></div>"
             "</div>"
             "<div style='height:80px;background-color:rgb(200,100,50)'>"
             "<div style='height:80px;background-color:rgba(255,255,255,0.5)'></div>"
             "</div>",
             "div{margin:0;padding:0}", {}, QSize(400, 600));
        require(blend.pages() == 1, "Alpha blending fixture must fit on one page");
        const auto page = blend.image(0);
        const auto sample = [&](int band) { return page.pixelColor(200, band * 80 + 40); };

        const auto whiteOverWhite = sample(0);
        std::printf("rgba(255,255,255,0.6) over white: (%d,%d,%d)\n", whiteOverWhite.red(),
                    whiteOverWhite.green(), whiteOverWhite.blue());
        require(whiteOverWhite == QColor(255, 255, 255),
                "Translucent white over white paper produced a near-white band");

        require(sample(1) == QColor(255, 255, 255),
                "Fully transparent white over white did not stay white");
        require(sample(2) == QColor(255, 255, 255),
                "Fully opaque white over white did not stay white");

        const auto midOverWhite = sample(3);
        // 0.5 alpha => opaque=128, alpha=127: round((255*127 + c*128)/255)
        require(qAbs(midOverWhite.red() - 177) <= 1 && qAbs(midOverWhite.green() - 202) <= 1
                        && qAbs(midOverWhite.blue() - 227) <= 1,
                "Intermediate translucent color over white was inaccurate");

        const auto selfOverSelf = sample(4);
        require(selfOverSelf == QColor(200, 100, 50),
                "Translucent non-white color over identical background shifted");

        const auto whiteOverColor = sample(5);
        require(qAbs(whiteOverColor.red() - 228) <= 1 && qAbs(whiteOverColor.green() - 178) <= 1
                        && qAbs(whiteOverColor.blue() - 153) <= 1,
                "Translucent white over colored background was inaccurate");

        // Also check 8-bit grayscale FillRect (ApplyAlphaGray8).
        LVGrayDrawBuf gray(16, 16, 8);
        gray.Clear(0xFFFFFF);
        // CREngine inverted alpha: 0x66 = 102 (~0.6 opacity)
        gray.FillRect(0, 0, 16, 16, 0x66FFFFFF);
        require(gray.GetScanLine(8)[8] == 255,
                "8-bit grayscale translucent white over white did not stay 255");
    }
}
