#include "engine/blaze/adapter/engine_document.h"
#include "check.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "render/ruled_lines.h"
#include "support/reading_density.h"
#include <QGuiApplication>
#include <QTemporaryDir>

namespace {
using namespace kobalt;
using render::RuledLines;
constexpr QSize page{ 800, 1000 };
constexpr int margin = 40;

RuledLines lines(const char *style = "solid", const char *shade = "medium")
{
    return RuledLines::parse(QString::fromLatin1(style), QString::fromLatin1(shade), {}, 0,
                             readingPpi.load());
}

void open(EngineDocument &model, const QByteArray &body, QJsonObject settings = {},
          QSize size = page)
{
    const auto data =
            test::epub({ { "c.xhtml",
                           "<html xmlns='http://www.w3.org/1999/xhtml' lang='en'><head><style>"
                           "p,h1,div,table{margin:0;text-indent:0}</style></head><body>"
                                   + body + "</body></html>" } },
                       { "Ruled lines" });
    settings["font_pixels"] = 32;
    settings["line_spacing"] = 150;
    settings["line_spacing_version"] = 1;
    settings["margin_pixels"] = margin;
    settings["top_margin_pixels"] = 20;
    settings["bottom_margin_pixels"] = 20;
    QString error;
    require(model.openResources(test::memoryResources(data), test::resourceSizes(data), size,
                                settings, &error),
            qPrintable(error));
}

void change(EngineDocument &model, const char *key, const QJsonValue &value)
{
    const QJsonObject settings{ { QString::fromLatin1(key), value } };
    require(model.applyAppearance(appearance::Patch(settings)), "Cannot change ruled lines");
}

void rule(EngineDocument &model, const char *style)
{
    change(model, "ruled_lines", style);
}

// The rows that differ between two images, joined into bands. Glyphs that touch
// a rule can hide a part of it, so each band spans its first to last change.
QVector<QRect> changes(const QImage &before, const QImage &after, const QRect &area)
{
    QVector<QRect> bands;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        int left = -1, right = -1;
        for (int x = area.left(); x <= area.right(); ++x)
            if (before.pixel(x, y) != after.pixel(x, y)) {
                left = left < 0 ? x : left;
                right = x;
            }
        if (left < 0)
            continue;
        const QRect row(left, y, right - left + 1, 1);
        if (!bands.isEmpty() && bands.last().bottom() + 1 == y)
            bands.last() |= row;
        else
            bands.append(row);
    }
    return bands;
}

QVector<QRect> rules(const QByteArray &body, const QJsonObject &settings = {}, int number = 0)
{
    EngineDocument model(test::readerFonts());
    open(model, body, settings);
    const auto plain = model.image(number);
    rule(model, "solid");
    return changes(plain, model.image(number), plain.rect());
}

const QByteArray sentence = "The keeper wrote the hour in the book on every evening. ";
const QRect column(margin, 0, page.width() - 2 * margin, page.height());

// A dotted rule can start or end between two dots.
void requireColumnWide(const QVector<QRect> &bands, const char *message, int slack = 0)
{
    require(!bands.isEmpty(), message);
    for (const auto &band : bands)
        require(band.left() >= column.left() && band.left() <= column.left() + slack
                        && band.right() <= column.right() && band.right() >= column.right() - slack,
                message);
}

void settingAndPages()
{
    const QByteArray body = ("<p>" + sentence.repeated(9) + "</p>").repeated(20);
    EngineDocument model(test::readerFonts());
    open(model, body);
    require(model.state().value("ruled_lines").toString() == "off", "Ruled lines default to off");
    const auto plain = model.image(1);
    require(model.goTo(model.pageStart(1)), "Cannot open the second page");
    const auto anchor = model.position();
    const int pages = model.pages();
    QStringList starts;
    for (int index = 0; index < pages; ++index)
        starts.append(model.pageStart(index));
    require(pages > 2, "The fixture needs several pages");

    for (const auto *style : { "solid", "dotted" }) {
        rule(model, style);
        require(model.state().value("ruled_lines").toString() == style, "The style was not kept");
        require(model.pages() == pages && model.position() == anchor,
                "Ruled lines changed the pages or the position");
        for (int index = 0; index < pages; ++index)
            require(model.pageStart(index) == starts[index], "Ruled lines moved a page break");
        const auto ruled = model.image(1);
        requireColumnWide(changes(plain, ruled, column), "A rule must span the column",
                          QString(style) == "dotted" ? lines().dotPeriod() : 0);
        // Rules lie behind the letters: a black pixel stays black.
        for (int y = 0; y < plain.height(); ++y)
            for (int x = 0; x < plain.width(); ++x)
                require(qGray(plain.pixel(x, y)) != 0 || qGray(ruled.pixel(x, y)) == 0,
                        "A rule covered a letter");

        EngineDocument preview(test::readerFonts());
        QString error;
        require(preview.openPreview(model, page, &error), qPrintable(error));
        require(preview.image(1) == ruled, "The preview must have the same rules");
        EngineDocument reopened(test::readerFonts());
        open(reopened, body, { { "ruled_lines", style } });
        require(reopened.pages() == pages && reopened.image(1) == ruled,
                "Reopening must give the same pages and rules");
    }
    rule(model, "unknown");
    require(model.state().value("ruled_lines").toString() == "off", "An unknown style must be off");
    require(model.image(1) == plain, "Turning rules off must restore every pixel");
}

void cachedLayout()
{
    const QByteArray body = "<p>" + sentence.repeated(40) + "</p>";
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create the layout cache");
    QImage plain, ruled;
    {
        EngineDocument model(test::readerFonts());
        model.setDocumentCache(directory.path(), "ruled", "ruled-test", 4096);
        open(model, body);
        plain = model.image(0);
        rule(model, "solid");
        ruled = model.image(0);
        require(model.saveDocumentCache(), "Cannot save the layout cache");
    }
    for (const auto *style : { "off", "solid" }) {
        EngineDocument model(test::readerFonts());
        model.setDocumentCache(directory.path(), "ruled", "ruled-test", 4096);
        open(model, body, { { "ruled_lines", style } });
        require(model.openedFromCache(), "Ruled lines must not invalidate a cached layout");
        require(model.image(0) == (QString(style) == "off" ? plain : ruled),
                "A cached layout must follow the current setting");
    }
}

void inkAndDarkMode()
{
    const QByteArray body = "<p>Short</p>";
    for (const bool dark : { false, true })
        for (const auto *style : { "solid", "dotted" }) {
            EngineDocument model(test::readerFonts());
            open(model, body, { { "dark_mode", dark } });
            const auto plain = model.image(0);
            rule(model, style);
            int previous = 256;
            for (const auto *shade : { "lightest", "light", "medium", "dark", "black" }) {
                change(model, "ruled_lines_shade", shade);
                const auto ruled = model.image(0);
                const auto bands = changes(plain, ruled, plain.rect());
                require(bands.size() == 1 && bands.first().height() == lines().thickness,
                        "One line of text must have one rule");
                const auto expected = lines(style, shade);
                const int light = qGray(expected.ink());
                require(light < previous && light % 17 == 0,
                        "Each shade must be darker than the last, in a gray of the panel");
                previous = light;
                int inked = 0;
                // Look right of the word, where nothing covers the rule.
                for (int x = page.width() / 2; x < column.right(); ++x) {
                    const int gray = qGray(ruled.pixel(x, bands.first().top()));
                    if (gray == qGray(plain.pixel(x, bands.first().top())))
                        continue;
                    ++inked;
                    require(gray == (dark ? 255 - light : light), "The rule has the wrong gray");
                }
                const int width = column.right() - page.width() / 2;
                require(expected.style == RuledLines::Style::Solid ? inked == width
                                                                   : qAbs(inked - width / 4) <= 2,
                        "The rule has the wrong pattern");
            }
        }
}

// The width of the rules is part of the setting. Their height on the page is not.
void widths()
{
    const QByteArray body = "<p>Several short words</p><p style='text-align:right'>Right</p>";
    EngineDocument model(test::readerFonts());
    open(model, body, { { "text_alignment", "publisher" } });
    const auto plain = model.image(0);
    rule(model, "solid");
    const auto margins = changes(plain, model.image(0), plain.rect());
    change(model, "ruled_lines_width", "text");
    const auto text = changes(plain, model.image(0), plain.rect());
    change(model, "ruled_lines_width", "page");
    const auto wide = changes(plain, model.image(0), plain.rect());
    require(margins.size() == 2 && text.size() == 2 && wide.size() == 2,
            "Every width must rule both lines");
    for (int line = 0; line < 2; ++line) {
        require(text[line].top() == margins[line].top() && wide[line].top() == margins[line].top(),
                "The width moved a rule up or down");
        require(wide[line].left() == 0 && wide[line].right() == page.width() - 1,
                "A page-wide rule must reach both edges");
        require(text[line].width() < column.width() / 2, "A text-wide rule must end at the words");
    }
    require(text[0].left() <= margin + 3 && qAbs(text[1].right() - column.right()) <= 3,
            "A text-wide rule must start and end with the words");
    change(model, "ruled_lines_width", "unknown");
    require(changes(plain, model.image(0), plain.rect()) == margins,
            "An unknown width must be the column");
}

// Each point moves the rules away from the text, also below the last line of a page.
void offsets()
{
    const auto shift = [](int points) { return qRound(points * readingPpi.load() / 72.0); };
    const auto check = [&shift](EngineDocument &model, const QTransform &turn, int direction) {
        const auto rotated = [&model, &turn] { return model.image(0).transformed(turn); };
        const auto plain = rotated();
        rule(model, "solid");
        const auto normal = changes(plain, rotated(), plain.rect());
        const int pages = model.pages();
        require(normal.size() > 5, "The page needs several rules");
        for (int points = 1; points <= 3; ++points) {
            change(model, "ruled_lines_offset", points);
            const auto moved = changes(plain, rotated(), plain.rect());
            require(model.state().value("ruled_lines_offset").toInt() == points
                            && model.pages() == pages && moved.size() == normal.size(),
                    "Moving the rules must keep every rule and the pages");
            for (int line = 0; line < moved.size(); ++line)
                require(moved[line].top() == normal[line].top() + direction * shift(points)
                                && moved[line].height() == normal[line].height(),
                        "A rule moved by the wrong distance");
        }
        for (const auto &invalid : { QJsonValue(4), QJsonValue(-1), QJsonValue("2") }) {
            change(model, "ruled_lines_offset", invalid);
            require(changes(plain, rotated(), plain.rect()) == normal,
                    "An unknown offset must not move the rules");
        }
    };
    EngineDocument horizontal(test::readerFonts());
    open(horizontal, "<p>" + sentence.repeated(60) + "</p>");
    check(horizontal, {}, 1);
    // Turned a quarter, the left of the page is at the top.
    EngineDocument upright(test::readerFonts());
    open(upright,
         "<div style='writing-mode:vertical-rl'><p>" + QByteArray("縦書きの文章。").repeated(60)
                 + "</p></div>");
    check(upright, QTransform().rotate(90), -1);
}

void blocks()
{
    requireColumnWide(rules("<h1>Heading</h1>"), "A heading must have a full rule");
    requireColumnWide(rules("<p style='text-align:center'>Centered</p>"),
                      "Centered text must have a full rule");
    requireColumnWide(rules("<p dir='rtl' lang='ar'>كتاب</p>"),
                      "Right-to-left text must have a full rule");
    requireColumnWide(rules("<blockquote style='margin:0 3em'><p>Quote</p></blockquote>"),
                      "An indented quote must have a full rule");
    requireColumnWide(rules("<ul><li>Item</li></ul>"), "A list item must have a full rule");

    require(rules("<p>One</p><p>&#160;</p><p style='margin-top:5em'>Two</p>").size() == 2,
            "Blank lines and gaps must have no rules");
    require(rules("<p>One</p><p>&#x2003;</p><p>Two</p>").size() == 2,
            "A paragraph containing only an em space must have no rule");
    require(rules("<p><img src='missing.png' alt='' width='90' height='90'/></p>").isEmpty(),
            "An image must have no rule");
    require(rules("<table><tr><td>Cell</td><td>Cell</td></tr></table>").isEmpty(),
            "A table must have no rules");
    require(rules("<p><ruby>漢字<rt>かんじ</rt></ruby></p>").size() == 1,
            "Ruby must not add a second rule");

    // Text in a box keeps its rule inside the border.
    const auto box = rules("<div style='border:2px solid black;padding:10px'>Boxed</div>");
    require(box.size() == 1 && box.first().left() >= column.left() + 12
                    && box.first().right() <= column.right() - 12
                    && box.first().width() > column.width() * 4 / 5,
            "A rule must stay inside its box");
    require(rules("<div style='border:2px solid black;padding:10px'>Boxed</div>",
                  { { "ruled_lines_width", "page" } })
                    == box,
            "A page-wide rule must stay inside a box too");

    // A link is underlined where the rule is, so it does not get two lines.
    EngineDocument link(test::readerFonts());
    open(link, "<p><u>nnnnnnnnnnnnnnn</u></p>");
    const auto underlined = link.image(0);
    rule(link, "solid");
    const auto bands = changes(underlined, link.image(0), column);
    require(bands.size() == 1
                    && qGray(underlined.pixel(column.left() + 20, bands.first().top())) < 64,
            "An underline must cover the rule");
}

void floats()
{
    const QByteArray body = "<div style='float:right;width:25%;height:4em'>Side</div><p>"
            + sentence.repeated(8) + "</p>";
    const auto bands = rules(body);
    require(bands.size() > 3, "The fixture needs lines beside and below the float");
    require(bands.first().left() == column.left()
                    && qAbs(bands.first().right() - (column.right() - column.width() / 4)) <= 2,
            "A rule must stop at a float");
    require(bands.last().left() == column.left() && bands.last().right() == column.right(),
            "A rule below the float must span the column");
}

void columns()
{
    EngineDocument model(test::readerFonts());
    open(model, "<p>" + sentence.repeated(60) + "</p>",
         { { "columns", 2 }, { "column_spacing", 80 } });
    const auto plain = model.image(0);
    rule(model, "solid");
    const auto ruled = model.image(0);
    const int half = page.width() / 2;
    for (const auto &area :
         { QRect(0, 0, half, page.height()), QRect(half, 0, half, page.height()) }) {
        const auto bands = changes(plain, ruled, area);
        require(bands.size() > 5, "Both columns must have rules");
        const int left = area.left() ? half + 40 : margin;
        for (const auto &band : bands)
            require(band.left() == left && band.right() == left + half - margin - 40 - 1,
                    "A rule must span its own column");
    }
    // Page-wide rules use the outer margins and leave the space between the columns free.
    change(model, "ruled_lines_width", "page");
    const auto wide = model.image(0);
    for (const auto &band : changes(plain, wide, QRect(0, 0, half, page.height())))
        require(band.left() == 0 && band.right() == half - 40 - 1,
                "A page-wide rule must reach the left edge");
    for (const auto &band : changes(plain, wide, QRect(half, 0, half, page.height())))
        require(band.left() == half + 40 && band.right() == page.width() - 1,
                "A page-wide rule must reach the right edge");

    // On a nearly square screen the outer margins can be wider than the columns.
    EngineDocument narrow(test::readerFonts());
    open(narrow, "<p>" + sentence.repeated(60) + "</p>",
         { { "two_columns_landscape", true },
           { "column_spacing_percent", 250 },
           { "ruled_lines_width", "page" } },
         { 800, 780 });
    change(narrow, "margin_pixels", 192);
    const auto paper = narrow.image(0);
    rule(narrow, "solid");
    const auto ink = narrow.image(0);
    for (const QRect area : { QRect(0, 0, 400, 780), QRect(400, 0, 400, 780) }) {
        const auto bands = changes(paper, ink, area);
        require(!bands.isEmpty(), "The narrow column must contain rules");
        for (const auto &band : bands)
            require(area.left() ? band.left() == 440 && band.right() == 799
                                : band.left() == 0 && band.right() == 359,
                    "Page-wide rules must cross wide outer margins and stop at the gutter");
    }
}

void vertical()
{
    EngineDocument model(test::readerFonts());
    open(model,
         "<div style='writing-mode:vertical-rl'><p>" + QByteArray("縦書きの文章。").repeated(20)
                 + "</p></div>");
    const auto plain = model.image(0);
    rule(model, "solid");
    const auto ruled = model.image(0);
    const QTransform turn = QTransform().rotate(90);
    const auto bands = changes(plain.transformed(turn), ruled.transformed(turn),
                               QRect(0, 0, page.height(), page.width()));
    require(bands.size() > 1, "Each vertical line must have a rule");
    for (const auto &band : bands)
        require(band.height() == lines().thickness && band.width() == bands.first().width()
                        && band.width() > page.height() / 2,
                "Vertical rules must be straight and equally long");
    change(model, "ruled_lines_width", "page");
    for (const auto &band : changes(plain.transformed(turn), model.image(0).transformed(turn),
                                    QRect(0, 0, page.height(), page.width())))
        require(band.width() == page.height(), "A page-wide vertical rule must reach both edges");

    for (const QByteArray mode : { "vertical-lr", "vertical-rl" }) {
        EngineDocument bordered(test::readerFonts());
        open(bordered,
             "<div style='writing-mode:" + mode + ";border:2px solid black;padding:8px'><p>"
                     + QByteArray("甲乙丙").repeated(21) + "</p></div>");
        const auto bare = bordered.image(0).transformed(turn);
        rule(bordered, "solid");
        const auto stripes = changes(bare, bordered.image(0).transformed(turn), bare.rect());
        require(stripes.size() >= 2, "Expected several bordered columns");
        for (const auto &stripe : stripes) {
            require(stripe.width() > page.width(),
                    "A vertical rule stopped at the screen width inside a border");
            for (int x = stripe.left(); x <= stripe.right(); ++x)
                require(qGray(bare.pixel(x, stripe.top())) > 128,
                        "A vertical rule crossed the paragraph border");
        }
    }

    EngineDocument mixed(test::readerFonts());
    open(mixed,
         "<p>Before</p><div style='writing-mode:vertical-rl;height:6em'>日本語</div>"
         "<p>After</p>");
    const auto horizontal = mixed.image(0);
    rule(mixed, "solid");
    const auto marked = mixed.image(0);
    const auto middle = changes(horizontal, marked, horizontal.rect());
    require(middle.size() == 3 && middle.at(1).height() > 40,
            "The vertical box must have a rule between the horizontal lines");
    require(middle.at(1).height() <= 6 * 32, "The vertical rule must stay inside its box");
}
} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal");
    QGuiApplication app(argc, argv);
    settingAndPages();
    cachedLayout();
    inkAndDarkMode();
    widths();
    offsets();
    blocks();
    floats();
    columns();
    vertical();
    return 0;
}
