#include "check.h"
#include "engine_fixtures.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "support/reading_density.h"
#include <QDir>
#include <QGuiApplication>
#include <memory>

namespace kobalt {
struct ReaderFootnoteProbe
{
    static ColumnView &view(EngineDocument &document) { return *document.engine_; }
};
} // namespace kobalt

using namespace kobalt;

// Line spacing below 100% makes a line box lower than its letters. Checks that
// no line is lost or repeated, and that a small margin keeps letters whole at
// the page edges. Without a margin, the edges may cut them.
//
// KOBALT_TIGHT_LINES_CAPTURE_DIR saves the pages of the mixed book.
namespace {
const QSize screen{ 1072, 1448 };

QRect inkBounds(const QImage &image)
{
    QRect result;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        int first = -1, last = -1;
        for (int x = 0; x < image.width(); ++x)
            if (qGray(row[x]) < 128) {
                first = first < 0 ? x : first;
                last = x;
            }
        if (first >= 0)
            result |= QRect(QPoint(first, y), QPoint(last, y));
    }
    return result;
}

void open(EngineDocument &document, const QByteArray &language, const QByteArray &body,
          QJsonObject settings, const QByteArray &styles = {})
{
    settings["line_spacing_version"] = 1;
    settings["font_pixels"] = settings.value("font_pixels").toInt(quarterPointPixels(35));
    const auto chapter =
            test::publisherHtml(body).replace("<head>", "<head><style>" + styles + "</style>");
    const auto files =
            test::publisherPackage(language, "Tight lines", { { "chapter.xhtml", chapter } },
                                   "<itemref idref='chapter.xhtml'/>");
    QString error;
    require(document.openResources(test::memoryResources(files), test::resourceSizes(files), screen,
                                   settings, &error),
            qPrintable(error));
}

QJsonObject tightSettings(int spacing, int verticalMargin)
{
    return { { "line_spacing", spacing },
             { "top_margin_pixels", verticalMargin },
             { "bottom_margin_pixels", verticalMargin } };
}

// Every line has the same letters, with marks above and tails below. The ink
// of a full page is then the ink of one line plus a whole number of line steps.
void wholeLettersAtPageEdges(const QString &face, int spacing, int verticalMargin)
{
    auto settings = tightSettings(spacing, verticalMargin);
    settings["font_face"] = face;
    const QByteArray line = "\xc3\x85gjpqy \xc3\x89gjpqy";
    EngineDocument single(test::readerFonts());
    open(single, "en", "<p>" + line + "</p>", settings);
    const auto one = inkBounds(single.image(0).convertToFormat(QImage::Format_RGB32));
    require(one.height() > 20, "The single line drew nothing");

    const int lines = 100;
    QByteArray body = "<p>" + line;
    for (int index = 1; index < lines; ++index)
        body += "<br/>" + line;
    EngineDocument full(test::readerFonts());
    open(full, "en", body + "</p>", settings);
    const int pitch = quarterPointPixels(35) * spacing / 100;
    int shown = 0;
    for (int page = 0; page < full.pages(); ++page) {
        const auto ink = inkBounds(full.image(page).convertToFormat(QImage::Format_RGB32));
        const int steps = ink.height() - one.height();
        require(ink.top() == one.top() && steps % pitch == 0,
                qPrintable(QString("%1 at %2%, margin %3, page %4 of %5 cuts a line: ink %6 to %7, "
                                   "one line %8 to %9, step %10")
                                   .arg(face)
                                   .arg(spacing)
                                   .arg(verticalMargin)
                                   .arg(page + 1)
                                   .arg(full.pages())
                                   .arg(ink.top())
                                   .arg(ink.bottom())
                                   .arg(one.top())
                                   .arg(one.bottom())
                                   .arg(pitch)));
        shown += steps / pitch + 1;
    }
    require(full.pages() > 1 && shown == lines, "A page break lost or repeated a line");
}

const QByteArray mixedStyles =
        ".drop::first-letter{float:left;font-size:3em;line-height:1;margin-right:.1em}"
        ".initial{float:left;font-size:3em;line-height:.9;margin-right:.1em}"
        "td{border:1px solid black;padding:.2em}";

QByteArray mixedBody()
{
    const QByteArray prose =
            "The quick reader jumped over a lazy paragraph, judging every page by its typography. "
            "\xc3\x89mile and \xc3\x85sa agreed: glyphs with long tails need some air between lines. ";
    QByteArray body = "<h1>Typography, judged by eye</h1><p class='drop'>" + prose.repeated(3)
            + "</p><h2>Subheading, going long enough to wrap onto a second "
              "line of the page</h2><p><span class='initial'>Q</span>"
            + prose.repeated(3)
            + "</p><p>Ruby: <ruby>\xe6\xbc\xa2<rt>\xe3\x81\x8b\xe3\x82\x93</rt>\xe5\xad\x97<rt>"
              "\xe3\x81\x98</rt></ruby> inside a line. <u>Underlined, with tails: gjpqy.</u> "
              "x<sup>2</sup> and H<sub>2</sub>O, <a href='#note'>a link</a>, "
              "<code>monospace_text()</code>. "
            + prose + "</p>";
    QByteArray notes;
    for (int section = 0; section < 5; ++section) {
        body += "<h3>Section " + QByteArray::number(section + 1) + "</h3><blockquote><p>" + prose
                + "</p></blockquote><ul><li>" + prose + "</li><li>Short item</li></ul><table>";
        for (int row = 0; row < 5; ++row)
            body += "<tr><td>Row " + QByteArray::number(row + 1) + "</td><td>" + prose
                    + "</td></tr>";
        body += "</table><p>" + prose.repeated(2) + "<a epub:type='noteref' href='#note"
                + QByteArray::number(section) + "'>" + QByteArray::number(section + 1)
                + "</a></p><p>" + prose.repeated(2) + "</p>";
        // Together at the end, because each footnote starts a page of its own.
        notes += "<aside epub:type='footnote' id='note" + QByteArray::number(section)
                + "'><p>Footnote, page " + QByteArray::number(section + 1) + ". " + prose
                + "</p></aside>";
    }
    return body + "<p id='note'>The end, gjpqy.</p>" + notes;
}

QByteArray verticalBody()
{
    // No page may start with the ruby itself: a page's text then has its reading
    // in place of its base.
    QByteArray body = "<h1>\xe5\x90\xbe\xe8\xbc\xa9\xe3\x81\xaf\xe7\x8c\xab</h1>";
    for (int index = 0; index < 48; ++index)
        body += "<p>\xe3\x80\x8c<ruby>\xe5\x90\xbe\xe8\xbc\xa9<rt>\xe3\x82\x8f\xe3\x81\x8c\xe3\x81\xaf\xe3\x81\x84"
                "</rt></ruby>"
                + QByteArray(
                          "\xe3\x81\xaf\xe7\x8c\xab\xe3\x81\xa7\xe3\x81\x82\xe3\x82\x8b\xe3\x80\x82"
                          "\xe5\x90\x8d\xe5\x89\x8d\xe3\x81\xaf\xe3\x81\xbe\xe3\x81\xa0\xe7\x84\xa1"
                          "\xe3\x81\x84\xe3\x80\x82")
                          .repeated(12)
                + "</p>";
    return body;
}

// The text of every page in order, without spaces.
QString pageTexts(EngineDocument &document)
{
    lString32 text;
    auto &view = ReaderFootnoteProbe::view(document);
    for (int page = 0; page < document.pages(); ++page)
        text += view.getPageText(false, page);
    return QString::fromUtf8(UnicodeToUtf8(text).c_str()).simplified().remove(' ');
}

void wholeBook(const char *name, const QByteArray &language, const QByteArray &body,
               QJsonObject settings, const QByteArray &styles)
{
    const auto captures = qEnvironmentVariable("KOBALT_TIGHT_LINES_CAPTURE_DIR");
    QString expected;
    int previousPages = 0;
    for (const int spacing : { 100, 90, 80 }) {
        settings["line_spacing"] = spacing;
        EngineDocument document(test::readerFonts());
        open(document, language, body, settings, styles);
        const auto text = pageTexts(document);
        if (spacing == 100)
            expected = text;
        require(text.size() > 1000 && text == expected,
                qPrintable(QString("%1 at %2% lost, repeated or moved text")
                                   .arg(QLatin1String(name))
                                   .arg(spacing)));
        require(!previousPages || document.pages() < previousPages,
                "Tighter lines did not reduce the page count");
        previousPages = document.pages();
        // The same document must lay out again for each spacing.
        require(document.style(document.fontSize(), 150) && document.pages() > previousPages
                        && document.style(document.fontSize(), spacing)
                        && document.pages() == previousPages && document.spacing() == spacing,
                "A spacing change reused another layout");
        if (captures.isEmpty())
            continue;
        require(QDir().mkpath(captures), "Cannot create the capture directory");
        for (int page = 0; page < document.pages(); ++page)
            require(document.image(page).save(QString("%1/%2-%3-%4.png")
                                                      .arg(captures, QLatin1String(name))
                                                      .arg(spacing)
                                                      .arg(page + 1, 2, 10, QLatin1Char('0'))),
                    "Cannot save a page");
    }
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication application(argc, argv);
    readingPpi = 300;
    for (const auto *face : { "Libron", "NV Garamond", "NV Jost" })
        for (const int spacing : { 100, 90, 80 })
            for (const int margin : { 21, 60 })
                wholeLettersAtPageEdges(face, spacing, margin);
    auto settings = tightSettings(100, readingPixels(defaultVerticalMarginDesign));
    settings["inpage_footnotes"] = true;
    wholeBook("mixed", "en", mixedBody(), settings, mixedStyles);
    settings.remove("inpage_footnotes");
    wholeBook("vertical", "ja", verticalBody(), settings, "body{writing-mode:vertical-rl}");
    return 0;
}
