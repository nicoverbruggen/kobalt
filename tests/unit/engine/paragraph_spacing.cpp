#include "engine/blaze/adapter/engine_document.h"
#include "check.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include <QDir>
#include <QGuiApplication>
#include <QTemporaryDir>

namespace {
std::shared_ptr<kobalt::ResourceCache>
resources(const QByteArray &body, QMap<QString, qint64> &sizes,
          const QByteArray &paragraphCss =
                  "p{margin:2em 0!important;padding:.25em 0;text-indent:1em}")
{
    const auto data = kobalt::test::epub(
            { { "c.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>body{background:white}"
                        + paragraphCss + "</style></head><body>" + body + "</body></html>" } },
            { "Paragraph gaps" });
    sizes = kobalt::test::resourceSizes(data);
    return kobalt::test::memoryResources(data);
}

QRect word(kobalt::EngineDocument &model, const QString &text)
{
    const auto hits = model.searchPage(text, 0).hits;
    require(hits.size() == 1, qPrintable(text + " is missing or duplicated on the first page"));
    QRect result;
    for (const auto &rect : model.rangeRects(hits.first().start, hits.first().end))
        result = result.united(rect);
    require(!result.isEmpty(), "Paragraph word has no rendered bounds");
    return result;
}

// Checks publisher scene spacing with custom gaps, normalization and a warm cache.
void sceneBreakSpacing(const QSize &size)
{
    for (bool normalize : { false, true }) {
        const struct
        {
            const char *attributes;
            bool trailing = false;
            const char *before = "";
            const char *after = "";
            const char *css = "p{margin:0;padding:0}";
            bool narrow = false;
        } cases[] = {
            { "class='scene-break' style='margin-bottom:4em'", true },
            { "class='scene-break' style='margin-top:2em'" },
            { "style='margin-top:2em'" },
            { "style='padding-top:2em'" },
            { "style='padding-top:2em'", false, "<hr/>" },
            { "style='padding-top:2em'", false, "<div class='scene-break'>", "</div>" },
            { "style='margin-top:80px'", false, "", "", "p{margin:.25em 0 0;padding:0}" },
            { "style='padding-top:8%'", false, "", "", "p{margin:0;padding:1% 0 0}" },
            { "style='padding-top:8%'", false, "<hr/>" },
            { "style='padding-top:8%'", false, "", "<hr/>", "p{margin:0;padding:1% 0 0}" },
            { "style='padding-top:20px'", false, "", "", "p{margin:0;padding:8% 0 0}", true }
        };

        for (const auto &scene : cases) {
            QMap<QString, qint64> sizes;
            const QByteArray opening = scene.narrow ? "<div style='width:200px'>" : "";
            const QByteArray closing = scene.narrow ? "</div>" : "";
            const auto source = resources(
                    opening
                            + "<p>Firstmarker Ordinary paragraph with enough words for paragraph normalization to consider it ordinary prose.</p>"
                              "<p>Secondmarker Ordinary paragraph with enough words for paragraph normalization to consider it ordinary prose.</p>"
                            + scene.before + "<p " + scene.attributes
                            + ">Scenemarker The next scene begins here with enough words to look like a regular paragraph.</p>"
                            + scene.after
                            + "<p>Lastmarker This paragraph follows the scene opening.</p>"
                            + closing,
                    sizes, scene.css);
            QTemporaryDir cache(QDir::currentPath() + "/scene-break-cache-XXXXXX");
            require(cache.isValid(), "Cannot create scene break cache");
            const QJsonObject settings{ { "font_pixels", 40 },
                                        { "line_spacing", 150 },
                                        { "line_spacing_version", 1 },
                                        { "beautifier_spacing", normalize } };
            QString error;
            kobalt::EngineDocument model(kobalt::test::readerFonts());
            model.setDocumentCache(cache.path(), QByteArray(64, 'a'), "scene-break", 1024 * 1024);
            require(model.openResources(source, sizes, size, settings, &error), qPrintable(error));
            const auto ordinaryGap = [](kobalt::EngineDocument &book) {
                return word(book, "Secondmarker").top() - word(book, "Firstmarker").top();
            };
            const auto sceneGap = [trailing = scene.trailing](kobalt::EngineDocument &book) {
                return trailing
                        ? word(book, "Lastmarker").top() - word(book, "Scenemarker").top()
                        : word(book, "Scenemarker").top() - word(book, "Secondmarker").top();
            };
            const auto publisher = model.image(0);
            const int publisherOrdinary = ordinaryGap(model);
            const int publisherScene = sceneGap(model);
            require(publisherScene > publisherOrdinary, "Fixture has no publisher scene gap");
            int compactOrdinary = publisherOrdinary;
            for (int percent : { 0, 25 }) {
                require(model.applyAppearance(
                                kobalt::appearance::Patch({ { "paragraph_spacing", percent } })),
                        "Cannot set paragraph spacing around the scene break");
                if (percent == 0)
                    compactOrdinary = ordinaryGap(model);
                require(ordinaryGap(model) == compactOrdinary + 40 * percent / 100,
                        "Protecting scene spacing changed the ordinary paragraph override");
                require(sceneGap(model) >= publisherScene,
                        qPrintable(QString("Custom spacing reduced the scene gap for %1")
                                           .arg(QString::fromLatin1(scene.attributes))));
            }
            require(model.saveDocumentCache(), "Cannot cache scene break spacing");
            kobalt::EngineDocument restored(kobalt::test::readerFonts());
            restored.setDocumentCache(cache.path(), QByteArray(64, 'a'), "scene-break",
                                      1024 * 1024);
            require(restored.openResources(source, sizes, size, model.state(), &error),
                    qPrintable(error));
            require(restored.openedFromCache() && restored.image(0) == model.image(0),
                    "Cached reopening changed the scene break");
            require(restored.applyAppearance(
                            kobalt::appearance::Patch({ { "paragraph_spacing", -1 } }))
                            && restored.image(0) == publisher,
                    "Publisher did not restore the scene and paragraph gaps");
        }
    }
}

// The opening text size does not decide whether mixed CSS lengths mark a scene gap.
void sceneSpacingAfterFontChange(const QSize &size)
{
    QMap<QString, qint64> sizes;
    const auto source = resources("<p>Firstmarker Ordinary paragraph.</p>"
                                  "<p style='margin-top:16px'>Scenemarker Mixed units.</p>"
                                  "<p>Lastmarker Ordinary paragraph.</p>",
                                  sizes, "p{margin:1em 0 0;padding:0}");
    QJsonObject settings{ { "font_pixels", 25 }, { "paragraph_spacing", 25 } };
    QString error;
    kobalt::EngineDocument resized(kobalt::test::readerFonts());
    require(resized.openResources(source, sizes, size, settings, &error), qPrintable(error));
    settings["font_pixels"] = 60;
    kobalt::EngineDocument fresh(kobalt::test::readerFonts());
    require(fresh.openResources(source, sizes, size, settings, &error), qPrintable(error));
    require(resized.applyAppearance(kobalt::appearance::Patch({ { "font_pixels", 60 } })),
            "Cannot change the scene spacing fixture font size");
    require(resized.image(0) == fresh.image(0),
            "The opening font size changed custom scene spacing after reflow");
}
// Measures first-line positions before and after toggling the opening exception.
void openingIndent(const QSize &size)
{
    const QByteArray start =
            "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'>"
            "<head><style>p{margin:0;text-indent:1em}"
            ".scene-gap{margin-top:14px;text-indent:0}"
            ".small-gap{margin-top:2px;text-indent:0}</style></head><body>";
    const auto html = start
            + "<p data-kobalt-paragraph-opening='1'>Plainmarker starts an unmarked spine file.</p>"
              "<p>Othermarker continues the prose.</p>"
              "<header><h2>Chapter heading</h2></header>"
              "<div><p>Chaptermarker begins the chapter.</p>"
              "<p>Followmarker continues it.</p></div>"
              "<hr/><p>Rulemarker follows a horizontal rule.</p>"
              "<p class='scene-break' style='text-align:center'>***</p>"
              "<p>Ornamentmarker follows a named separator.</p>"
              "<p><span>************************</span></p>"
              "<p>Shortmarker follows a short ornament.</p>"
              "<p><span>*************************</span></p>"
              "<p>Limitmarker follows an ornament at the limit.</p>"
              "<p><span>“This paragraph starts with a quotation mark and has enough text to exceed "
              "the separator limit even if each character needed four bytes.”</span></p>"
              "<p>Longmarker follows long text.</p>"
              "<p>&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;&#160;"
              "Prefixmarker follows enough spaces to fill the prefix but the rest is body text.</p>"
              "<p>Beforemarker precedes the scene gap.</p>"
              "<p class='scene-gap'>Gapmarker starts a scene with publisher spacing.</p>"
              "<p>Aftermarker continues the scene.</p>"
              "<p class='small-gap'>Smallmarker has a small ordinary gap.</p>"
              "<p>Textmarker continues here.</p>"
              "<p class='page-break'></p><p>Pagebreakmarker follows an ordinary page marker.</p>"
              "<section epub:type='section'><p>Sectionmarker starts a section.</p></section>"
              "<section epub:type='section'><h2>Items</h2><ul><li>An item</li></ul></section>"
              "<p>Outsidemarker follows a section with a list but no prose.</p>"
              "<blockquote><h3>Heading in a quotation</h3></blockquote>"
              "<p>Quotemarker follows the quote.</p></body></html>";
    const auto data = kobalt::test::epub({ { "c.xhtml", html } }, { "Openings" });
    QJsonObject settings{ { "font_pixels", 40 },
                          { "text_alignment", "left" },
                          { "paragraph_indent", 0 } };
    QString error;
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    require(model.openResources(kobalt::test::memoryResources(data),
                                kobalt::test::resourceSizes(data), size, settings, &error),
            qPrintable(error));
    require(model.state().value("paragraph_indent_skip_opening").toBool(),
            "Older settings did not default to skipping opening indents");
    QStringList openings{ "Chaptermarker", "Rulemarker",    "Ornamentmarker",
                          "Gapmarker",     "Sectionmarker", "Shortmarker" };
    QStringList continuation{ "Plainmarker",   "Othermarker", "Followmarker", "Beforemarker",
                              "Aftermarker",   "Smallmarker", "Textmarker",   "Pagebreakmarker",
                              "Outsidemarker", "Quotemarker", "Limitmarker",  "Longmarker",
                              "Prefixmarker" };
    QMap<QString, int> flush;
    for (const auto &marker : openings + continuation)
        flush.insert(marker, word(model, marker).left());
    require(model.applyAppearance(kobalt::appearance::Patch({ { "paragraph_indent", 100 } })),
            "Cannot set custom indentation for openings");
    for (const auto &marker : openings)
        require(word(model, marker).left() == flush.value(marker),
                qPrintable(marker + " received a custom indent"));
    for (const auto &marker : continuation)
        require(word(model, marker).left() == flush.value(marker) + 40,
                qPrintable(marker + " lost its custom indent"));
    require(model.applyAppearance(
                    kobalt::appearance::Patch({ { "paragraph_indent_skip_opening", false } })),
            "Cannot turn off the opening exception");
    for (const auto &marker : openings)
        require(word(model, marker).left() == flush.value(marker) + 40,
                qPrintable(marker + " did not regain a custom indent"));

    kobalt::test::EpubPackage package{ "Openings with a contents entry" };
    package.spineAttributes = "toc='toc-ncx'";
    const auto withToc = kobalt::test::epub(
            { { "c.xhtml", start + "<p>Beforemarker precedes the contents target.</p>"
                                   "<a id='opening'></a><p>Tocmarker starts the entry.</p>"
                                   "<p>Aftermarker continues it.</p></body></html>" },
              { "toc.ncx",
                "<ncx xmlns='http://www.daisy.org/z3986/2005/ncx/' version='2005-1'>"
                "<navMap><navPoint id='chapter'><navLabel><text>Chapter</text></navLabel>"
                "<content src='c.xhtml#opening'/></navPoint></navMap></ncx>" } },
            package);
    require(model.openResources(kobalt::test::memoryResources(withToc),
                                kobalt::test::resourceSizes(withToc), size, settings, &error),
            qPrintable(error));
    const int tocStart = word(model, "Tocmarker").left();
    const int afterToc = word(model, "Aftermarker").left();
    require(model.applyAppearance(kobalt::appearance::Patch({ { "paragraph_indent", 100 } })),
            "Cannot set custom indentation near a contents target");
    require(word(model, "Tocmarker").left() == tocStart
                    && word(model, "Aftermarker").left() == afterToc + 40,
            "An authored contents entry did not mark exactly its first prose paragraph");

    package.version = "3.0";
    package.spine = QStringList{ "c.xhtml" };
    package.spineAttributes.clear();
    auto withPageList = kobalt::test::epub(
            { { "c.xhtml", withToc.value("c.xhtml") },
              { "nav.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'>"
                "<body><nav epub:type='page-list'><ol>"
                "<li><a href='c.xhtml#opening'>12</a></li>"
                "</ol></nav></body></html>" } },
            package);
    withPageList["book.opf"].replace("id='nav-xhtml'", "id='nav-xhtml' properties='nav'");
    require(model.openResources(kobalt::test::memoryResources(withPageList),
                                kobalt::test::resourceSizes(withPageList), size, settings, &error),
            qPrintable(error));
    require(!model.printedPages().isEmpty(), "The fixture has no printed page navigation");
    const int pageStart = word(model, "Tocmarker").left();
    require(model.applyAppearance(kobalt::appearance::Patch({ { "paragraph_indent", 100 } }))
                    && word(model, "Tocmarker").left() == pageStart + 40,
            "A printed page link was treated as a chapter or section start");
}
} // namespace

// Checks paragraph gap and first-line indent overrides, Publisher restoration, special blocks and cached reopening.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QSize size(1072, 1800);
    QString error;
    const int originalPpi = kobalt::readingPpi.load();
    kobalt::readingPpi.store(212);
    sceneBreakSpacing(size);
    sceneSpacingAfterFontChange(size);
    openingIndent(QSize(size.width(), 3200));
    for (int ppi : { 212, 300 })
        for (bool dark : { false, true }) {
            kobalt::readingPpi.store(ppi);
            const QJsonObject settings{ { "font_pixels", 40 },
                                        { "line_spacing", 150 },
                                        { "line_spacing_version", 1 },
                                        { "text_alignment", "publisher" },
                                        { "dark_mode", dark } };
            QMap<QString, qint64> sizes;
            // A zero-width frame and an ordinary adjacent-paragraph margin still allow custom spacing.
            const auto source = resources(
                    "<h2>Chapter heading</h2><div style='border-width:0;border-style:solid'>"
                    "<p>Firstmarker ordinary prose.</p><p>Secondmarker ordinary prose.</p></div>",
                    sizes,
                    "p{margin:0 0 2em!important;padding:.25em 0;text-indent:1em}"
                    "p+p{margin-top:1em!important}");
            QTemporaryDir cache(QDir::currentPath() + "/paragraph-cache-XXXXXX");
            require(cache.isValid(), "Cannot create paragraph cache");
            kobalt::EngineDocument model(kobalt::test::readerFonts());
            model.setDocumentCache(cache.path(), QByteArray(64, 'a'), "paragraph-gap", 1024 * 1024);
            require(model.openResources(source, sizes, size, settings, &error), qPrintable(error));
            const auto publisher = model.image(0);
            require(model.applyAppearance(kobalt::appearance::Patch({ { "line_spacing", 200 } }))
                            && model.image(0) != publisher,
                    "Line spacing did not change prose inside a zero-width frame");
            require(model.applyAppearance(kobalt::appearance::Patch({ { "line_spacing", 150 } }))
                            && model.image(0) == publisher,
                    "Restoring line spacing changed the original frame");
            require(model.state().value("paragraph_spacing").toInt() == -1,
                    "Older book did not use Publisher spacing");
            const auto anchor = model.position();
            require(model.applyAppearance(
                            kobalt::appearance::Patch({ { "paragraph_spacing", 0 } })),
                    "Cannot remove paragraph gaps");
            const auto compact = model.image(0);
            const auto first = word(model, "Firstmarker"), second = word(model, "Secondmarker");
            require(compact != publisher, "Removing publisher gaps did not change layout");
            for (int percent : { 25, 50, 100, 200 }) {
                require(model.applyAppearance(
                                kobalt::appearance::Patch({ { "paragraph_spacing", percent } })),
                        "Cannot set a custom paragraph gap");
                require(word(model, "Secondmarker").top() - word(model, "Firstmarker").top()
                                == second.top() - first.top() + 40 * percent / 100,
                        "Paragraph gap does not follow the text size");
                require(word(model, "Firstmarker").left() == first.left(),
                        "Paragraph gap changed indentation");
                require(model.position() == anchor, "Paragraph gap lost the reading anchor");
                kobalt::EngineDocument preview(kobalt::test::readerFonts());
                require(preview.openPreview(model, size, &error), qPrintable(error));
                require(preview.image(0) == model.image(0),
                        "Preview paragraph gap differs from the book");
            }
            require(model.saveDocumentCache(), "Cannot cache paragraph markers");
            kobalt::EngineDocument restored(kobalt::test::readerFonts());
            restored.setDocumentCache(cache.path(), QByteArray(64, 'a'), "paragraph-gap",
                                      1024 * 1024);
            require(restored.openResources(source, sizes, size, model.state(), &error),
                    qPrintable(error));
            require(restored.openedFromCache() && restored.image(0) == model.image(0),
                    "Cached paragraph layout changed");
            require(restored.applyAppearance(
                            kobalt::appearance::Patch({ { "paragraph_spacing", 0 } }))
                            && restored.image(0) == compact,
                    "Cached book lost its paragraph markers");
            require(model.applyAppearance(
                            kobalt::appearance::Patch({ { "paragraph_spacing", -1 } }))
                            && model.image(0) == publisher,
                    "Publisher did not restore authored spacing");
            for (const auto &invalid : { QJsonValue(-2), QJsonValue(201), QJsonValue(true),
                                         QJsonValue("50"), QJsonValue(1.5) })
                require(!model.applyAppearance(
                                kobalt::appearance::Patch({ { "paragraph_spacing", invalid } }))
                                && model.image(0) == publisher,
                        "Invalid paragraph spacing changed the book");
            require(model.applyAppearance(kobalt::appearance::Patch({ { "paragraph_indent", 0 } })),
                    "Cannot remove paragraph indentation");
            const int unindented = word(model, "Secondmarker").left();
            for (int percent : { 50, 100, 200, 300 }) {
                require(model.applyAppearance(
                                kobalt::appearance::Patch({ { "paragraph_indent", percent } })),
                        "Cannot set paragraph indentation");
                require(word(model, "Secondmarker").left() - unindented == 40 * percent / 100,
                        "Paragraph indentation does not follow text size");
                require(model.state().value("paragraph_spacing").toInt() == -1,
                        "Indentation changed the independent spacing choice");
                require(model.position() == anchor, "Indentation lost the reading anchor");
                kobalt::EngineDocument preview(kobalt::test::readerFonts());
                require(preview.openPreview(model, size, &error), qPrintable(error));
                require(preview.image(0) == model.image(0),
                        "Preview changed paragraph indentation");
            }
            require(model.saveDocumentCache(), "Cannot cache paragraph indentation");
            kobalt::EngineDocument indented(kobalt::test::readerFonts());
            indented.setDocumentCache(cache.path(), QByteArray(64, 'a'), "paragraph-gap",
                                      1024 * 1024);
            require(indented.openResources(source, sizes, size, model.state(), &error),
                    qPrintable(error));
            require(indented.openedFromCache() && indented.image(0) == model.image(0),
                    "Cached reopening lost paragraph indentation");
            require(model.applyAppearance(kobalt::appearance::Patch({ { "paragraph_indent", -1 } }))
                            && model.image(0) == publisher,
                    "Publisher did not restore original indentation");
            for (const auto &invalid : { QJsonValue(-2), QJsonValue(301), QJsonValue(true),
                                         QJsonValue("100"), QJsonValue(1.5) })
                require(!model.applyAppearance(
                                kobalt::appearance::Patch({ { "paragraph_indent", invalid } }))
                                && model.image(0) == publisher,
                        "Invalid indentation changed the book");

            // Each example contains only protected content, so every pixel must stay.
            for (const auto &body :
                 { QByteArray("<h2>Heading</h2><p class='chapter-title'>Paragraph heading</p>"),
                   QByteArray(
                           "<p role='heading'>Accessible heading</p><p style='text-align:center'>Centered text</p>"),
                   QByteArray(
                           "<blockquote><p>Quoted text</p></blockquote><ul><li><p>List text</p></li></ul>"),
                   QByteArray("<div class='poem'><p>Verse line</p><p>Another line</p></div>"),
                   QByteArray(
                           "<p style='white-space:pre-wrap'>Preformatted text</p><p style='border:1px solid black'>Boxed text</p>"),
                   QByteArray(
                           "<figure><p>Figure caption</p></figure><table><tr><td><p>Table text</p></td></tr></table>") }) {
                const auto special = resources(body, sizes);
                kobalt::EngineDocument protectedBook(kobalt::test::readerFonts());
                require(protectedBook.openResources(special, sizes, size, settings, &error),
                        qPrintable(error));
                const auto before = protectedBook.image(0);
                require(protectedBook.applyAppearance(kobalt::appearance::Patch(
                                { { "paragraph_spacing", 0 }, { "paragraph_indent", 200 } }))
                                && protectedBook.image(0) == before,
                        "Paragraph adjustments changed a heading or special block");
            }
            for (const auto *side : { "top", "right", "bottom", "left" }) {
                const auto special = resources(
                        "<div style='border-width:0;border-style:solid;border-" + QByteArray(side)
                                + "-width:1px'><p>Firstmarker ordinary prose.</p><p>Secondmarker ordinary prose.</p></div>",
                        sizes);
                kobalt::EngineDocument framed(kobalt::test::readerFonts());
                require(framed.openResources(special, sizes, size, settings, &error),
                        qPrintable(error));
                const auto before = framed.image(0);
                require(framed.applyAppearance(kobalt::appearance::Patch(
                                { { "paragraph_spacing", 0 }, { "paragraph_indent", 200 } }))
                                && framed.image(0) == before,
                        "Paragraph adjustments changed text inside a visible border");
            }
        }
    kobalt::readingPpi.store(originalPpi);
}
