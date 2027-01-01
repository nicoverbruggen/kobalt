#include "check.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "engine_fixtures.h"
#include "engine/blaze/adapter/engine_document.h"
#include <lvtinydom.h>
#include <fb2def.h>
#include <QGuiApplication>

namespace {
void checkSiblingStyles()
{
    const auto render = [](const QByteArray &rule, const QByteArray &second) {
        auto chapter = kobalt::test::publisherHtml("<section><p>First line</p><p" + second
                                                   + ">Second line</p>"
                                                     "<p>Third line</p></section>");
        chapter.replace("</head>", "<style>" + rule + "</style></head>");
        const auto files = kobalt::test::epub({ { "c.xhtml", chapter } }, { "Sibling styles" });
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(files),
                                    kobalt::test::resourceSizes(files), QSize(700, 1000), {},
                                    &error),
                qPrintable(error));
        return model.image(0);
    };
    const auto reference = render(".second{font-size:180%}", " class='second'");
    require(!reference.isNull() && reference != render("", ""), "Missing change in paragraph size");
    require(render("section>p:nth-child(2){font-size:180%}", "") == reference,
            "A structural selector reused a sibling style");
    require(render("p+p{font-size:180%}p+p+p{font-size:100%}", "") == reference,
            "An adjacent selector reused a sibling style");
}

void checkTableStripes()
{
    const auto render = [](const QByteArray &selector) {
        auto chapter = kobalt::test::publisherHtml(
                "<h2>At the station</h2><table><tbody>"
                "<tr class='band'><td>le billet</td><td>ticket</td></tr>"
                "<tr><td>le quai</td><td>platform</td></tr>"
                "<tr class='band'><td>le trajet</td><td>journey</td></tr>"
                "<tr><td>le retard</td><td>delay</td></tr>"
                "<tr class='band'><td>la voie</td><td>track</td></tr>"
                "<tr><td>la sortie</td><td>exit</td></tr></tbody></table>");
        chapter.replace("</head>",
                        "<style>table{width:100%}td{padding:0.25em}" + selector
                                + "{background-color:#ccc}</style></head>");
        const auto files = kobalt::test::epub({ { "words.xhtml", chapter } }, { "Glossary" });
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(files),
                                    kobalt::test::resourceSizes(files), QSize(700, 1000), {},
                                    &error),
                qPrintable(error));
        return model.image(0);
    };
    const auto striped = render(".band");
    require(!striped.isNull() && striped != render(".none"), "Missing glossary row shading");
    for (const QByteArray formula : { "odd", "2n+1", "2n-1", "2n + 1", "+2n - 3", "-2n + 5" })
        require(render("tbody tr:nth-child(" + formula + ")") == striped,
                ("Wrong glossary row shading for " + formula).constData());
}

void checkSpanStyles()
{
    const auto render = [](const QByteArray &rule, const QByteArray &extra) {
        auto chapter = kobalt::test::publisherHtml("<p><span id='one'>First </span><span id='two'"
                                                   + extra + ">Second</span></p>");
        chapter.replace("</head>", "<style>" + rule + "</style></head>");
        const auto files = kobalt::test::epub({ { "c.xhtml", chapter } }, { "Span styles" });
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(files),
                                    kobalt::test::resourceSizes(files), QSize(700, 1000), {},
                                    &error),
                qPrintable(error));
        return model.image(0);
    };
    const auto reference = render("", " style='font-size:180%'");
    require(!reference.isNull() && reference != render("", ""), "Missing change in span size");
    for (const QByteArray selector :
         { "#two", "span#two", "span[id$=two]", "span+span", "span:nth-child(2)" })
        require(render(selector + "{font-size:180%}", "") == reference,
                "The second span reused the first span's style");
    QByteArray indexed;
    for (int i = 0; i < 128; ++i)
        indexed += "#unrelated" + QByteArray::number(i) + "{color:red}";
    require(render(indexed + "#two{font-size:180%}", "") == reference,
            "An indexed ID selector failed to style the second span");
}

void checkParagraphChildren()
{
    auto image = [](bool separate) {
        QByteArray body =
                "<p><span>First</span> <span>line</span></p><p><span>Second</span></p><p></p>"
                "<p>Third <em>word</em></p><p><span>Last</span></p>";
        if (separate) {
            int index = 0;
            for (int i = 0; (i = body.indexOf("<p>", i)) >= 0; ++i)
                body.insert(i + 2, " data-order='" + QByteArray::number(++index) + "'");
        }
        auto chapter = kobalt::test::publisherHtml(body);
        chapter.replace("</head>",
                        "<style>p{font-size:115%}p>span{font-style:italic}"
                        "p em{font-size:160%}</style></head>");
        const auto files = kobalt::test::epub({ { "c.xhtml", chapter } }, { "Inline styles" });
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(files),
                                    kobalt::test::resourceSizes(files), QSize(700, 1000), {},
                                    &error),
                qPrintable(error));
        return model.image(0);
    };
    const auto expected = image(true);
    require(!expected.isNull() && image(false) == expected,
            "A shared paragraph style changed the rendering of inline children");
}

void checkLegacyFontSize()
{
    ldomDocument document;
    auto *font = document.getRootNode()->insertChildElement(el_font);
    font->setAttributeValue(0, attr_size, U"-4 trailing");
    const char *css = "{ -cr-apply-func: css-font-size-from-size-attribute; }";
    LVCssDeclaration declaration;
    require(declaration.parse(css), "Cannot parse the legacy font-size hint");
    css_style_rec_t style;
    declaration.apply(&style, font);
    require(style.font_size == css_length_t(css_val_rem, 192),
            "A negative legacy font size must clamp to the smallest size");
}

// A length is stored times 256 in 32 bits. A larger number must stay large.
void checkLargeLengths()
{
    const auto width = [](const char *value) {
        const QByteArray css = QByteArray("{ width: ") + value + "; }";
        const char *cursor = css.constData();
        LVCssDeclaration declaration;
        require(declaration.parse(cursor), "Cannot parse the large length");
        css_style_rec_t style;
        declaration.apply(&style);
        require(style.width.type == css_val_px, "The large length lost its unit");
        return style.width.value;
    };
    require(width("300px") == 300 * 256, "An ordinary length changed");
    for (const char *value :
         { "8388607px", "8388608px", "16777217px", "33554532px", "99999999999999999999px" }) {
        require(width(value) >= 8388606 * 256, "A large length wrapped to a small one");
    }
}

// A mixed-case data URL in an external style sheet is independent of its directory.
void checkBackgroundImageUrls()
{
    const char *css = "{ background-image: url('DaTa:image/png;base64,AAAA'); }";
    LVCssDeclaration declaration;
    require(declaration.parse(css, false, nullptr, lString32(U"OPS/css/")),
            "Cannot parse the background image URL");
    css_style_rec_t style;
    declaration.apply(&style);
    require(style.background_image == "DaTa:image/png;base64,AAAA",
            "A data URL was resolved as a relative image path");
}

void checkCornerRadiusDeclarations()
{
    for (const char *value : { "4px 8px", "4px /* gap */ 8px", "4px / 8px", "4px" }) {
        const QByteArray property = QByteArray("border-top-left-radius: ") + value;
        const QByteArray css = "{" + property + ";}";
        const char *cursor = css.constData();
        LVCssDeclaration declaration;
        require(declaration.parse(cursor), "Cannot parse the corner radius declaration");

        css_style_rec_t style;
        declaration.apply(&style);
        const int vertical = QByteArray(value) == "4px" ? 4 : 8;
        require(style.border_radius_h[0] == css_length_t(css_val_px, 4 * 256)
                        && style.border_radius_v[0] == css_length_t(css_val_px, vertical * 256),
                "Corner radii must preserve both axis values");

        const QByteArray supports = property + ")";
        cursor = supports.constData();
        LVCssDeclaration condition;
        require(condition.parseAndCheckIfSupported(cursor),
                "@supports must recognize both corner radius values");
    }
}

// The document keeps a parsed style sheet while its text stays the same. A page
// or screen size in a condition, or an added sheet, needs a new parse.
void checkRepeatedStyleSheets()
{
    struct Document : ldomDocument
    {
        lUInt32 styles(const char *css, bool replace = true)
        {
            setStyleSheet(css, replace);
            return _ua_stylesheet.getHash();
        }
    } document;

    const char *plain = "p { color: red }";
    const auto first = document.styles(plain);
    require(document.styles(plain) == first, "The same style sheet gave other rules");
    require(document.styles("em { color: blue }", false) != first, "An added sheet had no effect");
    require(document.styles(plain) == first, "A repeated style sheet kept rules added after it");

    const char *sized = "p { color: red } @media (max-device-width: 700px) { p { color: blue } }";
    document.setScreenSize(600, 800);
    const auto narrow = document.styles(sized);
    document.setScreenSize(9000, 12000);
    require(document.styles(sized) != narrow, "A condition kept the result for the old screen");
    document.setScreenSize(600, 800);
    require(document.styles(sized) == narrow, "A condition missed a return to the first screen");
}

void checkClassSelectorIndex()
{
    ldomDocument document;
    auto *root = document.getRootNode();
    auto *ancestor = root->insertChildElement(document.getElementNameIndex("section"));
    ancestor->setAttributeValue(0, attr_class, U"chapter");
    auto *node = ancestor->insertChildElement(document.getElementNameIndex("p"));
    node->setAttributeValue(0, attr_class, U"item Aa accent accent ");
    auto *pseudo = node->insertChildElement(el_pseudoElem);
    pseudo->setAttributeValue(0, attr_Before, U"");
    auto *clone = root->insertChildElement(el_cloneNode);
    lString32 source;
    source << fmt::decimal(node->getDataIndex());
    clone->setAttributeValue(0, attr_SrcId, source.c_str());

    const char *one = ".item {", *two = ".other {", *three = "* {";
    LVCssSelector first;
    auto *other = new LVCssSelector;
    auto *universal = new LVCssSelector;
    first.setNext(other);
    other->setNext(universal);
    require(first.parse(one, &document) && other->parse(two, &document)
                    && universal->parse(three, &document),
            "Cannot parse class index candidates");
    LVCssClassIndex index;
    index.rebuild(&first);
    lUInt32 classes[] = { lString32(U"item").getHash(), lString32(U"item").getHash() };
    LVCssClassIndex::Cursor cursor(index, classes, 2);
    require(cursor.next() == &first && cursor.next() == universal && !cursor.next(),
            "Class index visited an irrelevant selector or visited a selector twice");

    const char *idRule = "#lead {";
    LVCssSelector byId;
    require(byId.parse(idRule, &document), "Cannot parse an ID selector");
    index.rebuild(&byId);
    LVCssClassIndex::Cursor unrelated(index, classes, 2);
    require(index.hasIds() && !unrelated.next(), "ID-only sheet visited an unrelated selector");
    const lUInt32 lead = lString32(U"lead").getHash();
    LVCssClassIndex::Cursor matching(index, &lead, 1);
    require(matching.next() == &byId && !matching.next(), "ID selector missing from index");

    LVStyleSheet scan(&document);
    auto &indexed = *document.getStyleSheet();
    // Aa and BB have the same class hash. The full matcher decides between them.
    const char *css = "* {color:#333} .Aa {color:#111} .BB {color:#999}"
                      ".item {background-color:#111} :is(.accent) {background-color:#222}"
                      ".accent {background-color:#333} .chapter > .item {text-align:right}"
                      "p.item {background-color:#444} .item::before {color:#123}";
    require(scan.parse(css) && indexed.parse(css), "Cannot parse the class selector fixture");
    auto compare = [&](LVStyleSheet &a, LVStyleSheet &b, ldomNode *target, int color) {
        css_style_rec_t expected, actual;
        a.apply(target, &expected);
        b.apply(target, &actual);
        require(actual == expected && actual.color.value == color,
                "Class index changed the cascade");
        std::unique_ptr<css_style_rec_t> beforeExpected(expected.pseudo_elem_before_style);
        std::unique_ptr<css_style_rec_t> beforeActual(actual.pseudo_elem_before_style);
        require(bool(beforeActual) == bool(beforeExpected)
                        && (!beforeActual || *beforeActual == *beforeExpected),
                "Class index changed the generated style");
    };
    compare(scan, indexed, node, 0x111111);
    compare(scan, indexed, clone, 0x111111);
    compare(scan, indexed, pseudo, 0x112233);
    compare(scan, indexed, ancestor, 0x333333);
    LVStyleSheet copied(indexed);
    compare(scan, copied, node, 0x111111);

    scan.push();
    indexed.push();
    LVStyleSheet imported(&document);
    require(imported.parse(".item {color:#456}"), "Cannot parse imported class rule");
    scan.merge(imported);
    indexed.merge(imported);
    compare(scan, indexed, node, 0x445566);
    {
        LVStyleSheet::ScopedPush nested(indexed);
        require(indexed.parse(".item {color:#789}"), "Cannot parse a nested class rule");
        LVStyleSheet expected(scan);
        require(expected.parse(".item {color:#789}"), "Cannot parse the reference class rule");
        compare(expected, indexed, node, 0x778899);
        indexed.push(); // Leave an unmodified scope for ScopedPush to unwind.
        compare(expected, indexed, node, 0x778899);
    }
    compare(scan, indexed, node, 0x445566);
    require(scan.pop() && indexed.pop(), "Cannot restore CSS scope");
    compare(scan, indexed, node, 0x111111);
    scan.clear();
    indexed.clear();
    require(scan.parse(".accent {color:#789}") && indexed.parse(".accent {color:#789}"),
            "Cannot replace the cleared stylesheet");
    compare(scan, indexed, node, 0x778899);
    scan.clear();
    indexed.clear();
    // An imported ID has a document prefix. Both a clone and a generated
    // pseudo-element must still match the original ID. Aa and BB collide.
    node->setAttributeValue(0, attr_id, U"_doc_fragment_7_ lead");
    const char *ids = "#lead {color:#456} #lead::before {color:#123} .item {color:#999}"
                      "#Aa {color:#789} #BB {color:#000}";
    require(scan.parse(ids) && indexed.parse(ids), "Cannot parse ID rules");
    compare(scan, indexed, node, 0x445566);
    compare(scan, indexed, clone, 0x445566);
    compare(scan, indexed, pseudo, 0x112233);
    LVStyleSheet idCopy(indexed);
    compare(scan, idCopy, node, 0x445566);
    node->setAttributeValue(0, attr_class, U"item");
    node->setAttributeValue(0, attr_id, U"Aa");
    compare(scan, indexed, node, 0x778899);
    auto *child = node->insertChildElement(document.getElementNameIndex("span"));
    scan.push();
    indexed.push();
    LVStyleSheet descendants(&document);
    require(descendants.parse("#Aa > * {color:#135}"), "Cannot parse ancestor ID rule");
    scan.merge(descendants);
    indexed.merge(descendants);
    compare(scan, indexed, child, 0x113355);
    require(scan.pop() && indexed.pop(), "Cannot restore ID rules");
    compare(scan, indexed, node, 0x778899);
    node->setAttributeValue(0, attr_class, U"item Aa accent accent ");
    scan.clear();
    indexed.clear();
    const char *equal = ".item {-cr-hint:no-presentational;color:#123}"
                        "p {-cr-hint:no-presentational;color:#456}"
                        ".accent {-cr-hint:no-presentational;color:#789}";
    require(scan.parse(equal) && indexed.parse(equal), "Cannot parse zero-weight selector rules");
    compare(scan, indexed, node, 0x778899);
}

} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkSiblingStyles();
    checkTableStripes();
    checkSpanStyles();
    checkParagraphChildren();
    checkBackgroundImageUrls();
    checkCornerRadiusDeclarations();
    checkLargeLengths();
    auto chapter = kobalt::test::publisherHtml(
            "<section class='chapter'><p class='lead accent'>A class selector test.</p>"
            "<p class='body'>The next line retains its publisher style.</p></section>");
    chapter.replace("</head>", "<link rel='stylesheet' href='book.css'/></head>");
    const QByteArray css = ".unused{display:none}.lead{font-size:160%}"
                           ".chapter>.accent{color:#912}.lead::before{content:'Initial '}"
                           "p.body{text-indent:2em}.body{font-style:italic}";
    QVector<QImage> pages;
    QStringList starts;
    for (bool indexed : { false, true }) {
        auto rules = css;
        // Attribute word matching has the same specificity as class matching
        // and goes through the ordinary selector chain.
        if (!indexed) {
            for (const char *name : { "unused", "lead", "chapter", "accent", "body" })
                rules.replace(QByteArray(".") + name, QByteArray("[class~='") + name + "']");
        }
        const auto files = kobalt::test::publisherPackage(
                "en", "Publisher class selectors",
                { { "first.xhtml", chapter }, { "second.xhtml", chapter }, { "book.css", rules } },
                "<itemref idref='first.xhtml'/><itemref idref='second.xhtml'/>");
        QMap<QString, qint64> sizes;
        for (auto it = files.cbegin(); it != files.cend(); ++it)
            sizes.insert(it.key(), it.value().size());
        QString error;
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        auto resources = std::make_shared<kobalt::ResourceCache>(
                files.keys(),
                [&files](const QString &name, const kobalt::ResourceCache::Sink &sink, QString *) {
                    const auto &bytes = files[name];
                    return sink(bytes.constData(), bytes.size());
                },
                std::make_shared<std::atomic_bool>(false));
        require(model.openResources(resources, sizes, QSize(550, 800), {}, &error),
                qPrintable(error));
        if (indexed) {
            checkRepeatedStyleSheets();
            checkClassSelectorIndex();
            checkLegacyFontSize();
            require(model.pages() == pages.size(), "Class index changed the publisher page count");
        }
        for (int page = 0; page < model.pages(); ++page) {
            require(model.go(page), "Cannot open publisher fixture page");
            if (indexed) {
                require(model.position() == starts[page] && model.image(page) == pages[page],
                        "Class index changed publisher page starts or pixels");
            } else {
                starts.append(model.position());
                pages.append(model.image(page));
            }
        }
    }
}
