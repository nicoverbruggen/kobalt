#include "check.h"
#include "engine_fixtures.h"
#include "epub_images.h"
#include "reader_inputs.h"
#include "reading/opening_job.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/reader_source.h"
#include "engine/blaze/adapter/xml_entities.h"
#include "engine/blaze/extensions/embedded_font_cache.h"
#include "publication/image_policy.h"
#include "publication/xhtml_scan.h"
#include "support/diagnostics.h"
#include <QTemporaryDir>
#include "koblaze.h"
#include "lvimg.h"
#include "lvstream.h"
#include "lvxml.h"
#include "lvtinydom.h"
#include "lvfntman.h"
#include "textlang.h"
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QFileInfo>
#include <cstring>
#include <functional>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#include <QtEndian>
#include "publication/zip_resource.h"
#include <QDir>
#include "publication/publication.h"

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static ColumnView &view(EngineDocument &model) { return *model.engine_; }
};
} // namespace kobalt

namespace {
std::shared_ptr<ResourceCache> openPublication(EngineDocument &model, const test::BookFiles &files,
                                               std::function<bool(const QString &)> allowRead = {},
                                               const QJsonObject &saved = {})
{
    QMap<QString, qint64> sizes;
    for (auto it = files.cbegin(); it != files.cend(); ++it)
        sizes[it.key()] = it.value().size();
    auto source = std::make_shared<ResourceCache>(
            files.keys(),
            [files, allowRead](const QString &name, const ResourceCache::Sink &sink, QString *) {
                if (allowRead && !allowRead(name))
                    return false;
                const auto bytes = files.value(name);
                return sink(bytes.constData(), bytes.size());
            },
            std::make_shared<std::atomic_bool>(false), ResourceCache::Statistics{},
            [](const QString &name) {
                return name.endsWith("label.png") ? QSize(128, 64) : QSize();
            });
    QString error;
    require(model.openResources(source, sizes, { 600, 800 }, saved, &error), qPrintable(error));
    return source;
}

void checkCondensedFamily()
{
    QFile file(test::readerAssets().file("fonts/InstrumentSerif-Regular.ttf"));
    require(file.open(QIODevice::ReadOnly), "Missing static font");
    const auto regular = file.readAll();
    // Static condensed faces can share the regular family name. Set usWidthClass
    // to Condensed without changing the name records.
    auto condensed = regular;
    const auto table = condensed.indexOf("OS/2");
    require(table > 0, "Missing font width table");
    const auto offset = qFromBigEndian<quint32>(condensed.constData() + table + 8);
    require(offset + 8 < quint32(condensed.size()), "Invalid font width table");
    qToBigEndian<quint16>(3, condensed.data() + offset + 6);
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create font directory");
    const auto path = directory.filePath("Condensed.ttf");
    for (bool both : { false, true }) {
        QFile output(both ? directory.filePath("Regular.ttf") : path);
        const auto &bytes = both ? regular : condensed;
        require(output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size(),
                "Cannot write sideloaded font");
        output.close();
        auto inputs = test::readerFonts();
        inputs.sources.sideloadDirectories.prepend(directory.path());
        EngineDocument model(inputs);
        bool found = false;
        for (const auto &font : model.fontCatalog())
            if (font.files == QStringList{ path } && font.family.endsWith(" Condensed"))
                found = model.fontFaces().contains(font.family);
        require(found, "Missing sideloaded condensed family");
    }
}

void checkPackageDirection()
{
    // W3C pkg-dir: a Latin prefix precedes a Hebrew or Arabic title. Neither
    // the language nor the direction of the title selects the page order.
    const auto check = [](QByteArray package, QByteArray field, QByteArray creator,
                          const char *titleDirection, const char *creatorDirection) {
        const QByteArray title =
                package.contains("rtl") ? "CSS: مغامرة جديدة!" : "CSS: הרפתקה חדשה!";
        auto files = test::publisherPackage(
                "en", title, { { "text.xhtml", test::publisherHtml("<p>Text.</p>") } },
                "<itemref idref='text.xhtml'/>");
        auto &opf = files["book.opf"];
        opf.replace("<package ", "<package " + package + " ");
        opf.replace("<dc:title>", "<dc:title " + field + ">");
        opf.replace("</metadata>",
                    "<dc:creator " + creator + ">Dave Cramer</dc:creator></metadata>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto state = model.state();
        require(model.title() == QString::fromUtf8(title) && model.author() == "Dave Cramer",
                "Direction changed the book identity");
        require(state.value("title_direction").toString() == titleDirection
                        && state.value("creator_directions").toString() == creatorDirection,
                "Lost package direction or field override in the reader header");
        require(!state.value("page_progression_rtl").toBool(),
                "Metadata direction changed the page order");
        require(!state.value("page_estimate").toObject().isEmpty(),
                "Metadata direction prevented saving whole-book counts");
        auto saved = state;
        saved["koblaze_first_spine_item"] = 0;
        saved["koblaze_last_spine_item"] = 0;
        EngineDocument chapter(test::readerFonts());
        chapter.setChapterSlices(chapterSlicePages());
        openPublication(chapter, files, {}, saved);
        require(chapter.partOfBook() && !chapter.roughPages().pagesEstimated
                        && chapter.roughPages().pages == model.pages(),
                "Metadata direction invalidated whole-book counts");
    };
    check("dir='ltr'", "dir='rtl'", {}, "r", "l");
    check({}, "dir='rtl'", {}, "r", "");
    check("dir='rtl'", {}, {}, "r", "r");
    check("dir='rtl'", "dir='auto'", {}, "", "r");
    check({}, "dir='auto'", {}, "", "");
    check({}, {}, {}, "", "");
    check({}, {}, "dir='rtl'", "", "r");
    check("dir='rtl'", "dir='ltr'", "dir='auto'", "l", "");
}

void checkHeadStylesheets()
{
    const auto render = [](const QByteArray &head) {
        auto chapter =
                test::publisherHtml("<p class='lead'>Opening line.</p><p>Always visible.</p>");
        chapter.replace("</head>", head + "</head>");
        const auto files = test::publisherPackage("en", "Head stylesheets",
                                                  { { "first.xhtml", chapter },
                                                    { "show.css", ".lead{display:block}" },
                                                    { "hide.css", ".lead{display:none}" } },
                                                  "<itemref idref='first.xhtml'/>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto page = model.image(0);
        require(!page.isNull(), "Cannot render the head stylesheet fixture");
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        require(model.image(0) == page, "Chapter and whole-book stylesheets differ");
        return page;
    };
    const QByteArray hide = "<style>.lead{display:none}</style>";
    const QByteArray show = "<link rel='stylesheet' href='show.css'/>";
    const auto visible = render({});
    const auto hidden = render(hide);
    require(visible != hidden, "The fixture must distinguish visible and hidden text");
    require(render("<style media='print'>.lead{display:none}</style>") == visible,
            "A print-only style hid screen text");
    require(render("<style media='screen'>.lead{display:none}</style>") == hidden,
            "A screen style was ignored");
    require(render("<style media='print and (color), screen'>.lead{display:none}</style>")
                    == hidden,
            "A print condition hid a matching screen alternative");
    require(render(hide + show) == visible && render(show + hide) == hidden,
            "Equal-specificity linked and embedded rules lost their source order");
    require(render(hide + "<link rel='stylesheet' media='print' href='show.css'/>") == hidden,
            "A print-only link overrode an embedded style");
    require(render("<style>.lead{display:block}</style>"
                   "<style media='screen'>@import url('hide.css');</style>")
                    == hidden,
            "An earlier style prevented a later style from importing CSS");
    require(render("<style media='print'>@import url('hide.css');</style>") == visible,
            "A print-only style imported CSS for the screen");
}

void checkChapterImageWrappers()
{
    auto files = test::engineBook(true, 4, 1);
    const auto plate = test::publisherHtml("<img src='colors.png'/>");
    files["OEBPS/c1.xhtml"] = "<!DOCTYPE html [<!ENTITY ink 'blue'>]>" + plate;
    files["OEBPS/c2.xhtml"] =
            test::publisherHtml("<div xml:base='maps/'><img src='colors.png'/></div>");
    files["OEBPS/c3.xhtml"] =
            test::publisherHtml("<img src='https://example.invalid/colors.png'/>");
    files["OEBPS/c4.xhtml"] =
            "<!DOCTYPE html [<!ENTITY ink 'a long descriptive color name'>]>" + plate;
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto chapters = model.chapters();
    require(chapters.size() == 4, "Missing image-wrapper chapters");
    require(chapters[0].labelImage == "OEBPS/colors.png",
            "A short entity declaration hid the chapter image");
    require(chapters[1].labelImage.isEmpty(), "Chapter preview ignored xml:base");
    require(chapters[2].labelImage.isEmpty(), "Chapter preview accepted an external image");
    require(chapters[3].labelImage.isEmpty(), "Chapter preview accepted a long entity declaration");
}

void checkChapterImageReuse()
{
    auto files = test::engineBook(true, 3, 1);
    const auto plate = QStringLiteral("OEBPS/c3.xhtml");
    files[plate] = test::publisherHtml("<img src='colors.png'/>");
    for (bool failFirstRead : { false, true }) {
        int reads = 0;
        bool readable = true;
        EngineDocument model(test::readerFonts());
        auto resources = openPublication(model, files, [&](const QString &name) {
            if (name != plate)
                return true;
            ++reads;
            return readable;
        });
        resources->releaseBytes();
        reads = 0;
        readable = !failFirstRead;
        const auto first = model.chapters();
        require(first.size() == 3 && reads > 0
                        && first.last().labelImage.isEmpty() == failFirstRead,
                "The whole-book TOC did not probe the image wrapper");
        readable = true;
        require(model.setChapterMode(true, {}, {}), "Could not switch to the first chapter");
        reads = 0;
        const auto next = model.chapters();
        require(next.size() == 3 && next.last().labelImage == "OEBPS/colors.png",
                "A layout change lost the chapter image");
        require(failFirstRead ? reads > 0 : reads == 0,
                "A new layout must reuse a completed wrapper probe and retry a failed read");
    }
}

void checkDeferredChapterImages()
{
    auto files = test::engineBook(true, 3, 1);
    files["OEBPS/c2.xhtml"] = files["OEBPS/c3.xhtml"] =
            test::publisherHtml("<img src='colors.png'/>");
    int reads = 0;
    EngineDocument model(test::readerFonts());
    model.deferOpeningScans = true;
    model.setChapterSlices(25);
    auto resources = openPublication(model, files,
                                     [&](const QString &name) {
                                         if (name == "OEBPS/c2.xhtml" || name == "OEBPS/c3.xhtml")
                                             ++reads;
                                         return true;
                                     },
                                     { { "koblaze_first_spine_item", 0 } });
    resources->releaseBytes();
    reads = 0;
    ReaderFrame first;
    captureChapters(first, model);
    require(model.partOfBook() && reads == 0 && first.chapters.size() == 3
                    && !first.chapters[2].position.isEmpty()
                    && first.chapters[2].labelImage.isEmpty(),
            "The first frame should have destinations without opening image wrappers");
    require(!model.prepareChapterImages([&] { return reads == 0; }) && reads == 1,
            "An interruption should stop the next wrapper read");
    resources->releaseBytes();
    require(model.prepareChapterImages([] { return true; }) && reads == 2,
            "A resumed probe should reuse completed files");
    const auto chapters = model.chapters();
    require(chapters[1].labelImage == "OEBPS/colors.png"
                    && chapters[2].labelImage == "OEBPS/colors.png"
                    && chapters[2].position == first.chapters[2].position
                    && first.chapters[1].labelImage.isEmpty(),
            "Deferred images changed the original frame or its destinations");
}

void checkChapterImageProbeLimit()
{
    auto files = test::engineBook(true, 129, 0);
    const auto prose = test::publisherHtml("<p>Prose</p>");
    const auto plate = test::publisherHtml("<img src='colors.png'/>");
    for (int i = 1; i <= 129; ++i)
        files[QString("OEBPS/c%1.xhtml").arg(i)] = i < 128 ? prose : plate;
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto check = [&] {
        const auto links = model.chapters();
        require(links.size() == 129 && links[127].labelImage == "OEBPS/colors.png"
                        && links[128].labelImage.isEmpty(),
                "Chapter image lookup exceeded or fell short of its 128-file limit");
    };
    check();
    require(model.setChapterMode(true, {}, {}), "Could not reopen the image probe fixture");
    check();
}

void checkChapterGlossary()
{
    const auto glossary =
            test::publisherHtml("<section epub:type='glossary'><p>Terms</p></section>");
    auto chapter = test::publisherHtml(
            "<p>Opening</p><section epub:type='glossary'><p>Local terms</p></section>");
    chapter.replace("<body>", "<body epub:type='chapter'>");
    auto files = test::publisherPackage(
            "en", "Glossaries",
            { { "one.xhtml", chapter },
              { "two.xhtml", test::publisherHtml("<p>More text</p>") },
              { "terms.xhtml", glossary } },
            "<itemref idref='one.xhtml'/><itemref idref='two.xhtml'/><itemref idref='terms.xhtml'/>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.mainTextHints().second == "/body/DocFragment[3]/body[1]/section[1]",
            "A glossary inside a chapter hid later text and the publication glossary");
}

void checkRepeatedBodyMatter()
{
    const auto chapter = [](const QByteArray &body) {
        auto bytes = test::publisherHtml(body);
        bytes.replace("<body>", "<body epub:type='bodymatter z3998:fiction'>");
        return bytes;
    };
    const auto story = chapter("<section epub:type='chapter'><p>Story</p></section>");
    const auto notes = test::publisherHtml("<section epub:type='backmatter'>Notes</section>");
    auto files = test::publisherPackage(
            "en", "Repeated bodies",
            { { "first.xhtml", story }, { "second.xhtml", story }, { "last.xhtml", notes } },
            "<itemref idref='first.xhtml'/><itemref idref='second.xhtml'/><itemref idref='last.xhtml'/>");
    const QString first = "/body/DocFragment[1]/body[1]";
    const QString second = "/body/DocFragment[2]";
    const QString end = "/body/DocFragment[3]/body[1]/section[1]";
    {
        EngineDocument model(test::readerFonts());
        int reads = 0;
        auto resources = openPublication(model, files, [&](const QString &) {
            ++reads;
            return true;
        });
        require(model.mainTextHints() == qMakePair(first, end),
                "A repeated body changed the range");
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        resources->releaseBytes();
        reads = 0;
        const auto body = second + "/body[1]";
        require(model.validMainTextRange(second, body) && !model.validMainTextRange(body, second)
                        && reads == 0,
                "The unloaded chapter lost its body order or required another read");
    }

    // A type can appear anywhere after the opening tag, with a different
    // prefix or an escaped value. The prefix read alone cannot rule it out.
    for (const auto &type : { "backmatter", "back&#109;atter" }) {
        files["second.xhtml"] =
                chapter("<p>" + QByteArray(2048, 'x')
                        + "</p><section xmlns:x='http://www.idpf.org/2007/ops' x:type = '" + type
                        + "'>Notes</section>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        require(model.mainTextHints() == qMakePair(first, second + "/body[1]/section[1]"),
                "A later boundary inside a repeated body was skipped");
    }

    files["first.xhtml"] = chapter("<section epub:type='index'>Local index</section>");
    files["second.xhtml"] = story;
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.mainTextHints() == qMakePair(first, end),
            "A later chapter failed to cancel a tentative end");
}

// A typed narrative passage must touch the main text in reading order.
void checkNarrativeBoundaries()
{
    const auto front = test::publisherHtml("<section epub:type='prologue'>Opening</section>");
    const auto story = test::publisherHtml("<section epub:type='bodymatter'>Story</section>");
    const auto back = test::publisherHtml(
            "<section epub:type='backmatter'><div id='last'>Closing</div>"
            "<section epub:type='epilogue'>Another ending</section>"
            "<section epub:type='prologue'>Next book preview</section></section>");
    const auto nav =
            test::publisherHtml("<nav epub:type='landmarks'><ol><li><a epub:type='epilogue' "
                                "href='back.xhtml#last'>Fin</a></li></ol></nav>");
    const QByteArray spine =
            "<itemref idref='front.xhtml'/><itemref idref='story.xhtml'/><itemref idref='back.xhtml'/>";
    auto files = test::publisherPackage("en", "Narrative boundaries",
                                        { { "front.xhtml", front },
                                          { "story.xhtml", story },
                                          { "back.xhtml", back },
                                          { "nav.xhtml", nav } },
                                        spine);
    files["book.opf"].replace("id=\"nav.xhtml\"", "properties='nav' id=\"nav.xhtml\"");
    const auto hints = [&]() {
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        return model.mainTextHints();
    };
    const QString opening = "/body/DocFragment[1]/body[1]/section[1]";
    const QString main = "/body/DocFragment[2]/body[1]/section[1]";
    const QString ending = "/body/DocFragment[3]/body[1]/section[1]";
    require(hints() == qMakePair(opening, ending + "/section[2]"),
            "The main range missed a typed narrative section or included the preview");

    files["back.xhtml"] =
            test::publisherHtml("<section epub:type='backmatter'><section><h2 id='last'>End</h2>"
                                "<p>Closing scene</p></section>Preview text</section>");
    {
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto end = model.mainTextHints().second;
        const auto text = ending + "/text()[1]";
        require(end == text + ".0" && model.textRange(end, text + ".7").text == "Preview",
                "The heading landmark lost its section or crossed into the following text");
    }
    files["back.xhtml"] = test::publisherHtml(
            "<section epub:type='backmatter'><section epub:type='chapter'><h2 id='last'>End</h2>"
            "<p>Closing scene</p><section epub:type='prologue'><h2>Preview</h2>"
            "<section epub:type='chapter'>Other story</section></section></section></section>");
    require(hints().second == ending + "/section[1]/section[1]",
            "A heading landmark in a chapter included its nested preview");

    files["back.xhtml"] = test::publisherHtml(
            "<section epub:type='backmatter'><section epub:type='chapter epilogue'>Ending</section>"
            "<section epub:type='prologue'>Preview</section></section>");
    require(hints().second == ending + "/section[2]",
            "A chapter-marked epilogue discarded the end and included the preview");
    files["back.xhtml"] =
            test::publisherHtml("<section epub:type='glossary'/><section epub:type='epilogue'/>"
                                "<section epub:type='chapter'>Story continues</section>"
                                "<section epub:type='backmatter'>Notes</section>");
    require(hints().second == "/body/DocFragment[3]/body[1]/section[4]",
            "An empty epilogue cut off a later chapter");
    files["back.xhtml"] = back;

    files["front.xhtml"] = test::publisherHtml("<p>Opening</p>");
    files["nav.xhtml"].replace("</ol>",
                               "<li><a epub:type='prologue' href='front.xhtml'>"
                               "Commencement</a></li></ol>");
    require(hints().first == "/body/DocFragment[1]/body[1]",
            "A whole-file landmark lost its prologue");
    files["nav.xhtml"] = nav;
    files["front.xhtml"] = front;
    files["front.xhtml"].replace("</body>", "<p>Credits</p></body>");
    files["back.xhtml"].replace("<div id='last'>", "<p>Credits</p><div id='last'>");
    require(hints() == qMakePair(main, ending), "Narrative flags crossed intervening content");

    files["front.xhtml"] = front;
    files["back.xhtml"] = back;
    files["book.opf"].replace("<itemref idref='front.xhtml'",
                              "<itemref linear='no' idref='front.xhtml'");
    files["book.opf"].replace("<itemref idref='back.xhtml'",
                              "<itemref linear='no' idref='back.xhtml'");
    require(hints() == qMakePair(main, ending), "A non-linear item extended the main range");

    files = test::publisherPackage(
            "en", "One file",
            { { "front.xhtml",
                test::publisherHtml("<section epub:type='prologue'>Opening</section>"
                                    "<section epub:type='bodymatter'>Main</section>"
                                    "<section epub:type='backmatter'><section epub:type='epilogue'>"
                                    "Closing</section></section>") } },
            "<itemref idref='front.xhtml'/>");
    require(hints() == qMakePair(opening, QString()),
            "Adjacent sections in a single file did not extend to the end of the book");
}

void checkUnloadedMainTextRange()
{
    auto files = test::publisherPackage(
            "en", "Main text",
            { { "front.xhtml", test::publisherHtml("<p>Front</p>") },
              { "body.xhtml",
                test::publisherHtml("<section epub:type='bodymatter'><p>Main</p></section>"
                                    "<section epub:type='backmatter'><p>Notes</p></section>") } },
            "<itemref idref='front.xhtml'/><itemref idref='body.xhtml'/>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto hints = model.mainTextHints();
    const QString root = "/body/DocFragment[2]/body";
    const auto start = root + "/section.0", end = root + "/section[2]";
    require(!hints.first.isEmpty() && !hints.second.isEmpty(),
            "Missing source boundaries in the second spine item");
    require(model.validMainTextRange(start, end), "The loaded chapter rejected its main text");
    QString error;
    require(model.showSpineItems(1, 1, &error), qPrintable(error));
    const auto paragraph = root + "/section[1]/p/text()";
    require(model.textRange(paragraph + ".0", paragraph + ".4").text == "Main",
            "A preceding placeholder changed the loaded chapter's paragraph position");
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    require(model.validMainTextRange(hints.first, hints.second),
            "The source boundaries were lost outside the chapter window");
    require(model.validMainTextRange(start, end),
            "Omitting first-child indices invalidated the unloaded chapter range");
    require(!model.validMainTextRange(end, start) && !model.validMainTextRange(start, hints.first),
            "Equivalent first-child positions changed the order of the boundaries");
}

void checkSavedMainTextBoundaries()
{
    const auto files = test::publisherPackage(
            "en", "Marked boundaries",
            { { "front.xhtml", test::publisherHtml("<p>Front</p>") },
              { "story.xhtml",
                test::publisherHtml("<section epub:type='bodymatter'><p>Main</p>"
                                    "</section><section epub:type='backmatter'>"
                                    "<p>Notes</p></section>") } },
            "<itemref idref='front.xhtml'/><itemref idref='story.xhtml'/>");
    const auto story = QStringLiteral("/body/DocFragment[2]");
    const auto front = QStringLiteral("/body/DocFragment[1]");
    const auto publisher = qMakePair(story + "/body[1]/section[1]", story + "/body[1]/section[2]");
    const auto mark = [](const QString &anchor) { return QJsonObject{ { "anchor", anchor } }; };
    for (bool reversed : { false, true }) {
        int reads = 0;
        EngineDocument model(test::readerFonts());
        auto resources = openPublication(model, files, [&](const QString &name) {
            if (name == "META-INF/container.xml")
                ++reads;
            return true;
        });
        resources->releaseBytes();
        reads = 0;
        model.mainTextMarks = { { "start", mark(front) }, { "end", mark(story) } };
        ReaderFrame frame;
        captureChapters(frame, model);
        require(!reads && frame.state.value("main_text_marks").toObject() == model.mainTextMarks
                        && frame.state.value("main_text_bounded").toBool(),
                "A marked frame read publisher boundaries or lost its saved range");

        model.releaseImages();
        QMap<QString, qint64> sizes;
        for (auto it = files.cbegin(); it != files.cend(); ++it)
            sizes.insert(it.key(), it.value().size());
        require(model.rebindResources(resources->fresh(), sizes), "Could not rebind marked book");
        model.mainTextMarks["end"] = mark(QStringLiteral(""));
        captureChapters(frame, model);
        require(!reads && frame.state.value("main_text_last").toInt() == -1,
                "An explicit end of book read the publisher range after a retained opening");

        model.mainTextMarks = reversed
                ? QJsonObject{ { "start", mark(story) }, { "end", mark(front) } }
                : QJsonObject{};
        captureChapters(frame, model);
        require(reads > 0 && model.mainTextHints() == publisher
                        && !model.mainTextMarks.contains("end")
                        && frame.state.value("main_text_marks").toObject() == model.mainTextMarks,
                "Clearing or reversing saved marks failed to restore the publisher boundaries");
    }
}

void checkBoundaryScanAcrossChapterMode()
{
    const auto files = test::publisherPackage(
            "en", "Chapter boundaries",
            { { "front.xhtml", test::publisherHtml("<p>Front</p>") },
              { "story.xhtml",
                test::publisherHtml("<section epub:type='bodymatter'><p>Main</p></section>"
                                    "<section epub:type='backmatter'><p>Notes</p></section>") } },
            "<itemref idref='front.xhtml'/><itemref idref='story.xhtml'/>");
    const auto section = QStringLiteral("/body/DocFragment[2]/body[1]/section");
    const auto expected = qMakePair(section + "[1]", section + "[2]");
    for (bool failFirstScan : { false, true }) {
        int reads = 0;
        bool fail = false;
        EngineDocument model(test::readerFonts());
        auto resources = openPublication(model, files, [&](const QString &name) {
            if (name != QStringLiteral("story.xhtml"))
                return true;
            ++reads;
            return !fail;
        });
        require(!model.partOfBook(), "Boundary scan fixture did not start in whole-book mode");
        resources->releaseBytes();
        reads = 0;
        fail = failFirstScan;
        // The range editor still needs the publisher defaults when both marks are set.
        model.mainTextMarks = { { "start", QJsonObject{ { "anchor", "/body/DocFragment[1]" } } },
                                { "end", QJsonObject{ { "anchor", "/body/DocFragment[2]" } } } };
        const auto first = model.mainTextHints();
        require(reads > 0 && (failFirstScan ? first != expected : first == expected),
                "The whole-book boundary scan did not exercise the selected resource");
        fail = false;
        require(model.setChapterMode(true, {}, {}) && model.partOfBook(),
                "Could not switch the boundary fixture to its first chapter");
        reads = 0;
        require(model.mainTextHints() == expected,
                "The chapter lost the complete boundaries of an unloaded spine item");
        require(failFirstScan ? reads > 0 : reads == 0,
                "The chapter must retry an incomplete scan and reuse a complete one");
    }
}

// A new engine can restore both a detected range and a completed scan with no
// range. A replacement EPUB or a failed scan must read the source again.
void checkSavedMainTextHints()
{
    for (bool marked : { false, true }) {
        const auto files = test::publisherPackage(
                "en", "Stored boundaries",
                { { "front.xhtml", test::publisherHtml("<p>Front</p>") },
                  { "story.xhtml",
                    test::publisherHtml(
                            marked ? "<section epub:type='bodymatter'><p>Main</p></section>"
                                     "<section epub:type='backmatter'><section epub:type='epilogue'>"
                                     "Ending</section>Preview</section>"
                                   : "<p>Body</p>") } },
                "<itemref idref='front.xhtml'/><itemref idref='story.xhtml'/>");
        int reads = 0;
        bool fail = false;
        const auto count = [&](const QString &name) {
            if (name != "story.xhtml")
                return true;
            ++reads;
            return !fail;
        };
        QJsonObject saved;
        QPair<QString, QString> expected;
        {
            EngineDocument model(test::readerFonts());
            model.setDocumentCache({}, "first", {}, 0);
            auto resources = openPublication(model, files, count);
            resources->releaseBytes();
            reads = 0;
            ReaderFrame frame;
            captureChapters(frame, model);
            expected = model.mainTextHints();
            require(reads > 0 && marked == !expected.first.isEmpty(), "Missing first scan");
            saved = frame.state;
            require(!saved.value("main_text_hints").toObject().isEmpty(),
                    "Missing boundary record");
        }
        {
            EngineDocument model(test::readerFonts());
            model.setDocumentCache({}, "first", {}, 0);
            openPublication(model, files);
            require(model.setChapterMode(true, {}, {}) && model.partOfBook(),
                    "Cannot stage the boundary scan in chapter mode");
            model.deferOpeningScans = true;
            ReaderFrame frame;
            captureChapters(frame, model);
            require(model.mainTextScanPending() && !frame.state.contains("main_text_hints"),
                    "An opening frame completed the boundary scan");
            int checks = 0;
            require(!model.prepareMainTextHints([&] { return ++checks == 1; })
                            && model.mainTextScanPending() && model.mainTextHintRecord().isEmpty(),
                    "An interrupted scan published incomplete boundaries");
            require(model.prepareMainTextHints([] { return true; }) && !model.mainTextScanPending()
                            && model.mainTextHints() == expected
                            && model.mainTextHintRecord()
                                    == saved.value("main_text_hints").toObject(),
                    "A cancelled boundary scan failed to resume");
        }
        if (marked) {
            auto old = saved.value("main_text_hints").toObject();
            old["end_order"] = -1;
            EngineDocument model(test::readerFonts());
            model.setDocumentCache({}, "first", {}, 0);
            openPublication(model, files, count, { { "main_text_hints", old } });
            require(model.mainTextHints() == expected
                            && model.mainTextHintRecord()
                                    == saved.value("main_text_hints").toObject(),
                    "Did not recover the missing text node order");
        }
        for (bool replaced : { false, true }) {
            EngineDocument model(test::readerFonts());
            model.setDocumentCache({}, replaced ? "second" : "first", {}, 0);
            auto resources = openPublication(model, files, count, saved);
            resources->releaseBytes();
            reads = 0;
            require(model.mainTextHints() == expected && (replaced ? reads > 0 : reads == 0),
                    "The publication fingerprint did not control boundary reuse");
            if (marked) {
                require(expected.second.endsWith("/text()[1].0")
                                && model.setChapterMode(true, {}, {}) && model.partOfBook(),
                        "Could not leave the epilogue outside the chapter window");
                require(model.validMainTextRange(expected.first, expected.second)
                                && !model.validMainTextRange(expected.second, expected.first),
                        "Lost source order inside one chapter");
            }
        }
        EngineDocument model(test::readerFonts());
        model.setDocumentCache({}, "first", {}, 0);
        auto resources = openPublication(model, files, count);
        resources->releaseBytes();
        fail = true;
        model.mainTextHints();
        require(model.mainTextHintRecord().isEmpty(), "Saved an interrupted scan");
    }
}

void checkBoxedMainTextBoundaries()
{
    const auto body = test::publisherHtml(
            "<div><p>Preface</p></div>"
            "<div epub:type='bodymatter' style='float:left'><span>Main</span><p>Story</p></div>"
            "<div epub:type='backmatter'><span>End</span><p>Notes</p></div>");
    EngineDocument model(test::readerFonts());
    openPublication(model,
                    test::publisherPackage("en", "Boxed anchors", { { "text.xhtml", body } },
                                           "<itemref idref='text.xhtml'/>"));
    const auto hints = model.mainTextHints();
    require(!hints.first.isEmpty() && !hints.second.isEmpty(), "Missing structural anchors");
    const auto openingText = [&](const QString &anchor, int length) {
        const auto text = anchor + "/span[1]/text()";
        return model.textRange(text + ".0", text + "." + QString::number(length)).text;
    };
    require(openingText(hints.first, 4) == "Main" && openingText(hints.second, 3) == "End",
            "Generated layout boxes changed the text at a source boundary");
}

// A shared href has one link destination but several independently restorable positions.
void checkRepeatedChapters()
{
    auto files = test::engineBook(false, 2, 1);
    files["OEBPS/book.opf"].replace("</spine>",
                                    "<itemref idref='c2'/><itemref idref='c2'/></spine>");
    files["OEBPS/c1.xhtml"] = test::publisherHtml("<p><a href='c2.xhtml'>Next</a></p>");
    files["OEBPS/c2.xhtml"] =
            test::publisherHtml("<p id='here'><a href='#here'>Local</a> repeated text</p>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.pages() == 4 && model.chapters().size() == 2, "Repeated spine item was lost");
    require(model.pagesOf({ model.chapters().last().position }).first() == 1,
            "Contents did not target the first copy");
    QStringList positions;
    for (int page = 0; page < 4; ++page) {
        require(model.go(page) || model.page() == page, "Cannot visit a repeated chapter");
        const auto links = model.pageLinks();
        require(links.size() == 1, "Missing chapter link");
        const auto link = model.linkDetails(links.first().source);
        require(model.pagesOf({ link.target }).first() == qMax(1, page),
                "A cross-document or fragment link landed on the wrong copy");
        positions.append(model.pageStart(page));
    }
    for (int page = 1; page < 4; ++page) {
        const auto &position = positions[page];
        Location location;
        require(model.locationOf(position, &location) && model.positionOf(location) == position
                        && model.spineItemOf(position) == page,
                "Shared location lost the repeated chapter");
        EngineDocument reopened(test::readerFonts());
        openPublication(reopened, files, {}, { { "position", position } });
        require(reopened.page() == page, "Saved position opened another copy");
    }
    for (int page = 1; page < 4; ++page) {
        Location location;
        require(model.showSpineItems(page, page) && model.goTo(positions[page])
                        && model.locationOf(positions[page], &location)
                        && model.positionOf(location) == positions[page],
                "Chapter window lost the bookmarked copy");
    }
}

void checkPackageSelection()
{
    auto files = test::engineBook(false, 2, 1);
    auto &container = files["META-INF/container.xml"];
    container.replace("<rootfiles>",
                      "<rootfiles><rootfile full-path='book.pdf' media-type='application/pdf'/>");
    container.replace("</rootfiles>",
                      "<rootfile full-path='other.opf' media-type='application/oebps-package+xml'/>"
                      "</rootfiles>");
    require(Publication::packagePath(container) == "OEBPS/book.opf",
            "The library did not select the first OPF rendition");
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("<dc:identifier ", "<dc-metadata><dc:identifier ");
    opf.replace("</metadata>",
                "</dc-metadata><x-metadata><meta name='calibre:series' content='Legacy'/>"
                "</x-metadata></metadata>");
    opf.replace("</package>", "<guide><reference type='text' href='c2.xhtml'/></guide></package>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.title() == "Native reader fixture" && model.author() == "Kobalt"
                    && ReaderLocationProbe::view(model).getSeriesName() == "Legacy",
            "Wrapped package metadata was lost");
    require(model.mainTextHints().first.startsWith("/body/DocFragment[2]"),
            "The boundary scan did not use the selected package");
    EngineDocument preview(test::readerFonts());
    QString error;
    require(preview.openPreview(model, model.viewport(), &error), qPrintable(error));
}

void checkChapterRecovery()
{
    auto files = test::engineBook(false, 2, 1);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("id=\"c2\"", "id='c2' fallback='replacement'");
    opf.replace("</manifest>",
                "<item id='replacement' href='copy.xhtml' media-type='application/xhtml+xml' "
                "fallback='c2'/></manifest>");
    opf.replace("</package>",
                "<guide><reference type='text' href='c2.xhtml'/>"
                "<reference type='index' href='copy.xhtml#end'/></guide></package>");
    files["OEBPS/toc.ncx"].replace("c2.xhtml", "c2.xhtml#start");
    files["OEBPS/c2.xhtml"] = "<html><head><link rel='stylesheet' href='hide.css'/></head></html>";
    files["OEBPS/hide.css"] = "p { display:none }";
    files["OEBPS/copy.xhtml"] =
            test::publisherHtml("<p id='start'>Recovered text</p><p id='end'>Index</p>");
    EngineDocument model(test::readerFonts());
    model.setDocumentCache({}, "recovered", {}, 0);
    openPublication(model, files);
    const auto hints = model.mainTextHints();
    require(hints.first == "/body/DocFragment[2]"
                    && hints.second == "/body/DocFragment[2]/body[1]/p[2]"
                    && model.mainTextHintRecord().value("start").toString() == hints.first,
            "The guide lost the original spine slot or its recovered chapter");
    EngineDocument restored(test::readerFonts());
    restored.setDocumentCache({}, "recovered", {}, 0);
    openPublication(restored, files, {}, { { "main_text_hints", model.mainTextHintRecord() } });
    require(restored.chapters().size() == 2
                    && restored.chapterBoundaryPosition(restored.chapters(), 1)
                            == "/body/DocFragment[2]/body[1]/p[1]",
            "Restored hints lost the NCX fragment inside the recovered chapter");
    require(model.spineItems().size() == 2 && model.spineItems().last() == "OEBPS/copy.xhtml"
                    && model.spineLocationNames().last() == "OEBPS/c2.xhtml"
                    && model.goTo(model.chapters().last().position)
                    && model.pageExcerpt(model.page()).contains("Recovered text"),
            "A chapter without a body lost its alternative or leaked its stylesheet");
    require(model.showSpineItems(1, 1)
                    && model.pageExcerpt(model.page()).contains("Recovered text"),
            "Chapter mode did not retry the failed spine item");
    EngineDocument preview(test::readerFonts());
    QString error;
    require(preview.openPreview(model, model.viewport(), &error)
                    && preview.pageExcerpt(preview.page()).contains("Recovered text"),
            "The preview did not retry the failed spine item");
}

// An unloaded chapter can have a different source after the first real parse.
void checkRecoveryBoundaries()
{
    auto files = test::engineBook(false, 2, 1);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("version=\"2.0\"", "version='3.0'");
    opf.replace("id=\"c2\"", "id='c2' fallback='replacement'");
    opf.replace("</manifest>",
                "<item id='replacement' href='copy.xhtml' media-type='application/xhtml+xml'/>"
                "</manifest>");
    files["OEBPS/c2.xhtml"] = "<html><head><title>No body</title></head></html>";
    files["OEBPS/copy.xhtml"] =
            test::publisherHtml("<section epub:type='bodymatter'><p>Recovered text</p></section>");
    EngineDocument model(test::readerFonts());
    model.setDocumentCache({}, "same", {}, 0);
    int reads = 0;
    const QJsonObject old{ { "version", 1 },
                           { "fingerprint", "same" },
                           { "spine_items", 2 },
                           { "start", "" },
                           { "end", "" } };
    openPublication(model, files,
                    [&](const QString &name) {
                        if (name == "OEBPS/copy.xhtml")
                            ++reads;
                        return true;
                    },
                    { { "koblaze_first_spine_item", 0 }, { "main_text_hints", old } });
    require(model.mainTextHints().first.isEmpty() && model.mainTextHintRecord().isEmpty()
                    && reads == 0,
            "An unparsed fallback was opened early or trusted for saved boundaries");
    require(model.showSpineItems(1, 1)
                    && model.mainTextHints().first.startsWith("/body/DocFragment[2]")
                    && model.mainTextHintRecord().value("version").toInt() == 3,
            "The recovered chapter did not replace provisional boundaries");
    require(model.showSpineItems(0, 0)
                    && model.mainTextHints().first.startsWith("/body/DocFragment[2]"),
            "A placeholder displaced the recovered chapter's boundaries");

    files["OEBPS/c1.xhtml"] = test::publisherHtml("<p><a href='c2.xhtml#hit'>Next</a></p>");
    files["OEBPS/copy.xhtml"].replace("<p>", "<p id='hit'>");
    files["OEBPS/book.opf"].replace("id=\"c1\"", "id='c1' fallback='replacement'");
    EngineDocument search(test::readerFonts());
    openPublication(search, files, {}, { { "koblaze_first_spine_item", 0 } });
    search.setChapterSlices(2);
    const auto links = search.pageLinks();
    require(links.size() == 1, "Missing recovery link");
    const auto link = links.first().source;
    require(search.linkDetails(link, false).kind == LinkKind::Passage,
            "The unparsed chapter ruled out a link to its replacement");
    const auto find = [&] {
        SearchBatch batch;
        batch.cursor.item = 1;
        do {
            batch = search.searchText("Recovered text", batch.cursor, 1);
        } while (!batch.done && batch.hits.isEmpty());
        return !batch.hits.isEmpty();
    };
    require(find() && find() && search.linkDetails(link, false).kind == LinkKind::Passage,
            "Search or link lookup used the placeholder instead of the recovered text");

    // Both chapters have alternatives. Two separate windows confirmed the paths.
    files["OEBPS/c2.xhtml"] = files.value("OEBPS/copy.xhtml");
    EngineDocument confirmed(test::readerFonts());
    confirmed.setDocumentCache({}, "confirmed", {}, 0);
    openPublication(confirmed, files, {}, { { "koblaze_first_spine_item", 0 } });
    const auto start = confirmed.mainTextHints().first;
    require(start.startsWith("/body/DocFragment[2]") && confirmed.mainTextHintRecord().isEmpty()
                    && confirmed.showSpineItems(1, 1)
                    && confirmed.mainTextHintRecord().value("start").toString() == start,
            "Confirming the original chapter did not make its completed scan reusable");
}

// A selected or successfully parsed fallback outranks an earlier possible retry.
void checkSharedFallbackPriority(bool retry)
{
    auto files = test::engineBook(false, 2, 1);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("id=\"c1\"", "id='c1' fallback='shared'");
    if (retry)
        opf.replace("id=\"c2\"", "id='c2' fallback='shared'");
    else
        opf.replace(
                "id=\"c2\" href=\"c2.xhtml\" media-type=\"application/xhtml+xml\"",
                "id='c2' href='c2.xhtml' media-type='application/octet-stream' fallback='shared'");
    opf.replace("</manifest>",
                "<item id='shared' href='shared.xhtml' media-type='application/xhtml+xml'/>"
                "</manifest>");
    files["OEBPS/c2.xhtml"] = "<html><head><title>No body</title></head></html>";
    files["OEBPS/shared.xhtml"] = test::publisherHtml("<p id='dest'>Selected text</p>");
    if (retry)
        files["OEBPS/c1.xhtml"] =
                test::publisherHtml("<p><a href='shared.xhtml#dest'>Next</a></p>");
    else
        files["OEBPS/c1.xhtml"] = files.value("OEBPS/c2.xhtml");
    opf.replace("</package>",
                "<guide><reference type='text' href='shared.xhtml'/></guide></package>");
    files["OEBPS/toc.ncx"].replace("c2.xhtml", "shared.xhtml");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    if (retry) {
        const auto links = model.pageLinks();
        require(links.size() == 1, "Missing shared fallback link");
        const auto destination = model.linkDetails(links.first().source);
        require(model.spineItemOf(destination.target) == 1,
                "An earlier inline link kept the speculative fallback destination");
    }
    require(model.mainTextHints().first == "/body/DocFragment[2]",
            "The guide preferred an earlier retry over the selected chapter");
    require(model.chapters().size() == 2 && model.goTo(model.chapters().last().position)
                    && model.spineItemOf(model.position()) == 1
                    && model.pageExcerpt(model.page()).contains("Selected text"),
            "A speculative alternative took the destination of a selected chapter");
}

void checkSpineImageWrapper()
{
    auto files = test::engineBook(true, 1, 1);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("id=\"colors\"", "id='colors' fallback='c1'");
    opf.replace("idref=\"c1\"", "idref='colors'");
    files["OEBPS/c1.xhtml"] = test::publisherHtml("<img src='colors.png'/>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.spineLocationNames().value(0) == "OEBPS/colors.png"
                    && model.imagesOnPages({ 0 }).contains("OEBPS/colors.png"),
            "The wrapper's image source became a link to the spine fragment");

    opf.replace("image/png", "image/tiff");
    opf.replace("colors.png", "colors.tif");
    files["OEBPS/colors.tif"] = "Unsupported";
    files["OEBPS/c1.xhtml"] = test::publisherHtml(
            "<p><object data='colors.tif' type='image/tiff'>Plate description</object></p>");
    EngineDocument unsupported(test::readerFonts());
    openPublication(unsupported, files);
    require(unsupported.pageExcerpt(0).contains("Plate description"),
            "An unchanged spine image path hid the object's text alternative");
}

// Use the static chapter only when its fallback chain has a readable target.
void checkScriptedFallback()
{
    for (const auto &id : { "static", "missing", "absent", "loop", "broken" }) {
        auto files = test::engineBook(false, 2, 1);
        auto &opf = files["OEBPS/book.opf"];
        opf.replace("id=\"c2\"",
                    QByteArray("id='c2' properties='svg scripted' fallback='") + id + "'");
        opf.replace(
                "</manifest>",
                "<item id='loop' href='other.bin' media-type='application/octet-stream' fallback='c2'/>"
                "<item id='absent' href='absent.xhtml' media-type='application/xhtml+xml'/>"
                "<item id='broken' href='broken.xhtml' media-type='application/xhtml+xml'/>"
                "<item id='static' href='plain.xhtml' media-type='application/xhtml+xml'/></manifest>");
        files["OEBPS/plain.xhtml"] =
                test::publisherHtml("<section epub:type='bodymatter'><p>Static text</p></section>");
        files["OEBPS/broken.xhtml"] = "<html><head><title>No body</title></head></html>";
        files["OEBPS/c2.xhtml"] = test::publisherHtml("<p>Original text</p>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        require(model.goTo(model.chapters().last().position)
                        && model.pageExcerpt(model.page())
                                   .contains(QByteArray(id) == "static" ? "Static text"
                                                                        : "Original text"),
                "Scripted chapter selected the wrong content");
        Location location;
        require(model.locationOf(model.position(), &location) && location.href == "OEBPS/c2.xhtml",
                "Scripted fallback lost the original chapter identity");
        if (QByteArray(id) == "static") {
            EngineDocument preview(test::readerFonts());
            QString error;
            require(preview.openPreview(model, model.viewport(), &error), qPrintable(error));
            require(preview.pageExcerpt(preview.page()).contains("Static text"),
                    "The text preview lost the selected fallback");
            // The bodymatter marker is defined for EPUB 3.
            opf.replace("version=\"2.0\"", "version=\"3.0\"");
            // A previous selection could be missing the replacement's landmarks.
            for (int version : { 1, 2 }) {
                QJsonObject old{ { "version", version },
                                 { "fingerprint", "same" },
                                 { "spine_items", 2 },
                                 { "start", "" },
                                 { "end", "" } };
                EngineDocument upgraded(test::readerFonts());
                upgraded.setDocumentCache({}, "same", {}, 0);
                openPublication(upgraded, files, {}, { { "main_text_hints", old } });
                require(upgraded.mainTextHints().first.startsWith("/body/DocFragment[2]")
                                && upgraded.mainTextHintRecord().value("version").toInt() == 3,
                        "Old boundaries hid the replacement chapter's body matter");
            }
        }
    }
}

void checkForeignChapterFallback()
{
    for (const auto &id : { "", "static", "via" }) {
        auto files = test::engineBook(false, 2, 1);
        auto &opf = files["OEBPS/book.opf"];
        QByteArray chapter("id='c2' properties='scripted'");
        if (*id)
            chapter += QByteArray(" fallback='") + id + "'";
        opf.replace("id=\"c2\"", chapter);
        opf.replace(
                "</manifest>",
                "<item id='foreign' href='source.bin' media-type='application/octet-stream' fallback='c2'/>"
                "<item id='via' href='via.bin' media-type='application/octet-stream' fallback='foreign'/>"
                "<item id='static' href='plain.xhtml' media-type='application/xhtml+xml'/></manifest>");
        opf.replace("idref=\"c2\"", "idref='foreign'");
        opf.replace("</spine>", "<itemref idref='c2'/><itemref idref='via'/></spine>");
        files["OEBPS/source.bin"] = "unsupported";
        files["OEBPS/via.bin"] = "unsupported";
        files["OEBPS/c2.xhtml"] = test::publisherHtml("<p>Scripted chapter</p>");
        files["OEBPS/plain.xhtml"] = test::publisherHtml("<p>Static chapter</p>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const bool plain = QByteArray(id) == "static";
        const auto href = plain ? "OEBPS/plain.xhtml" : "OEBPS/c2.xhtml";
        const auto text = plain ? "Static chapter" : "Scripted chapter";
        const auto names = model.spineLocationNames();
        require(names.value(1) == "OEBPS/source.bin" && names.value(2) == "OEBPS/c2.xhtml"
                        && names.value(3) == "OEBPS/via.bin",
                "A scripted fallback replaced a spine item's original identity");
        for (int slot : { 1, 2, 3 }) {
            require(model.spineItems().value(slot) == href && model.showSpineItems(slot, slot)
                            && model.pageExcerpt(model.page()).contains(text),
                    "Unsupported chapter lost its readable fallback");
        }
    }
}

// Recovery must leave the book readable. Diagnostics must not contain book text or paths.
void checkRecoveryDiagnostics()
{
    QTemporaryDir logs;
    require(logs.isValid(), "Cannot create diagnostics directory");
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    int unlisted = 0, malformed = 0;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "epub-unlisted-images")
            unlisted += event.value("count").toInt();
        if (event.value("event") == "epub-xhtml-error")
            ++malformed;
    });
    for (const bool omit : { false, true }) {
        auto files = test::engineBook(true, 1, 1);
        if (omit)
            files["OEBPS/book.opf"].replace(
                    "<item id=\"colors\" href=\"colors.png\" media-type=\"image/png\"/>", "");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        model.mainTextHints();
        require(!model.image(0).isNull() && (unlisted != 0) == omit,
                "The package scan missed an unlisted image or flagged a listed image");
    }
    for (const auto *body : { "<p::p>Text</p::p>", "<p>Text" })
        require(!measurePageEstimate(test::publisherHtml(body)).parsed,
                "The estimator accepted malformed XHTML");
    require(measurePageEstimate(test::publisherHtml("<p>Text</p>")).parsed && malformed == 2,
            "The chapter scan did not report both XML errors");
    setDiagnosticObserver({});
    pauseDiagnostics(true);
}

void checkDecodedChapterDirectory()
{
    require(LVCombineEpubPaths(U"OEBPS/Issue#1/", U"../colors.png#part/../end")
                    == U"OEBPS/colors.png#part/../end",
            "A parent segment in a fragment changed the image reference");
    require(LVCombineEpubPaths(U"OEBPS/Issue#1/", U"../colors.png?x=/../#part")
                    == U"OEBPS/colors.png?x=/../#part",
            "A parent segment in a query changed the image reference");
    const auto plate = [](const QByteArray &uri, const QString &member) {
        auto files = test::engineBook(true, 1, 0);
        files["OEBPS/book.opf"].replace("c1.xhtml", uri);
        files["OEBPS/toc.ncx"].replace("c1.xhtml", uri);
        files.remove("OEBPS/c1.xhtml");
        files[member] =
                test::publisherHtml("<p>Figure 1</p><p><img src='../colors.png' alt='Plate'/></p>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto page = model.image(0);
        require(model.showSpineItems(0, 0) && model.image(0) == page,
                "The parent-relative illustration changed in chapter layout");
        int blue = 0;
        for (int y = 0; y < page.height(); ++y)
            for (int x = 0; x < page.width(); ++x) {
                const auto pixel = page.pixel(x, y);
                if (qBlue(pixel) > qRed(pixel) + 60)
                    ++blue;
            }
        return blue;
    };
    const int plain = plate("Issue1/c1.xhtml", "OEBPS/Issue1/c1.xhtml");
    const int numbered = plate("Issue%231/c1.xhtml", "OEBPS/Issue#1/c1.xhtml");
    require(plain > 0 && numbered == plain, "Missing illustration in a numbered issue");
}

void checkInlineImageScheme()
{
    auto files = test::engineBook(true, 1, 0);
    const auto render = [&](const QByteArray &scheme) {
        const auto src = scheme + files["OEBPS/colors.png"].toBase64();
        files["OEBPS/c1.xhtml"] = test::publisherHtml(
                "<p>Plate</p>" + (scheme.isEmpty() ? QByteArray() : "<img src='" + src + "'/>"));
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        return model.image(0);
    };
    const auto plate = render("data:image/png;base64,");
    require(!plate.isNull() && plate != render({}) && plate == render("DaTa:IMAGE/png;base64,"),
            "A mixed-case data URL changed the embedded image");
}

// Resolve fallback images and parent segments identically in both layout modes.
void checkImageAlternatives()
{
    for (const auto &src : { "foreign.psd", "other.bin", "../../../OEBPS/colors.png",
                             ".././directory/../../OEBPS/colors.png", "colors.png" }) {
        auto files = test::engineBook(true, 1, 1);
        files["OEBPS/book.opf"].replace(
                "</manifest>",
                "<item id='a' href='foreign.psd' media-type='image/psd' fallback='b'/>"
                "<item id='b' href='other.bin' media-type='application/octet-stream' fallback='colors'/></manifest>");
        files["OEBPS/foreign.psd"] = "unsupported";
        files["OEBPS/c1.xhtml"] =
                test::publisherHtml(QByteArray("<p><img src='") + src + "'/></p>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto page = model.image(0);
        require(model.imagesOnPages({ 0 }).contains("OEBPS/colors.png")
                        && model.imageAt({}, "OEBPS/colors.png").size() == QSize(128, 64),
                "Image did not resolve inside the package");
        require(model.showSpineItems(0, 0) && model.image(0) == page,
                "Image alternative changed in chapter layout");
    }
}

// Untagged text keeps the package dictionary but has no inherited package language.
void checkContentLanguage()
{
    auto chapter =
            test::publisherHtml("<p><q>Plain</q></p><div xml:lang='fr-CA'><p><q>French</q></p>"
                                "<p lang='en'><q>English</q></p></div>");
    chapter.replace("</head>", "<style>p:lang(fr){word-break:break-all}</style></head>");
    EngineDocument model(test::readerFonts());
    openPublication(model,
                    test::publisherPackage("fr", "Languages", { { "text.xhtml", chapter } },
                                           "<itemref idref='text.xhtml'/>"));
    auto *doc = ReaderLocationProbe::view(model).getDocument();
    auto *plain = doc->nodeFromXPath(U"/body/DocFragment/body/p");
    auto *french = doc->nodeFromXPath(U"/body/DocFragment/body/div/p[1]");
    auto *english = doc->nodeFromXPath(U"/body/DocFragment/body/div/p[2]");
    require(plain && french && english, "Missing language fixture");
    auto *neutral = TextLangMan::getTextLangCfg(plain);
    require(neutral->getOpeningQuote(false)
                            != TextLangMan::getTextLangCfg(french)->getOpeningQuote(false)
                    && neutral->getOpeningQuote(false)
                            == TextLangMan::getTextLangCfg(english)->getOpeningQuote(false)
                    && neutral->getDefaultHyphMethod()
                            == TextLangMan::getTextLangCfg()->getDefaultHyphMethod(),
            "Untagged text inherited package quotes or lost its dictionary");
    require(plain->getStyle()->word_break != css_wb_break_all
                    && french->getStyle()->word_break == css_wb_break_all
                    && english->getStyle()->word_break != css_wb_break_all,
            "CSS language matching ignored inheritance or a local override");
}

// Only an inline SVG can share the containing document's paint rules.
void checkSvgPaint()
{
    const QByteArray shape =
            "<svg xmlns='http://www.w3.org/2000/svg' width='180' height='80'>"
            "<defs><pattern id='stripe' width='10%' height='100%' viewBox='0 0 18 80'>"
            "<rect width='9' height='80' fill='green'/></pattern></defs>"
            "<rect class='paint' width='180' height='80'/></svg>";
    const QByteArray css = ".paint{fill:url(#stripe)}";
    for (int kind = 0; kind < 3; ++kind) {
        auto files = test::engineBook(false, 1, 1);
        auto svg = shape;
        if (kind == 0) {
            svg.replace("</defs>", "<style><![CDATA[" + css + "]]></style></defs>");
            files["OEBPS/book.opf"]
                    .replace("c1.xhtml", "c1.svg")
                    .replace("application/xhtml+xml", "image/svg+xml");
            files["OEBPS/c1.svg"] = svg;
        } else {
            if (kind == 2) {
                svg.replace("</defs>", "<style>.paint{fill:green}</style></defs>");
                files["OEBPS/shape.svg"] = svg;
                files["OEBPS/book.opf"].replace(
                        "</manifest>",
                        "<item id='img' href='shape.svg' media-type='image/svg+xml'/></manifest>");
            }
            auto chapter =
                    test::publisherHtml(kind == 1 ? svg : QByteArray("<img src='shape.svg'/>"));
            chapter.replace("</head>", "<style>" + css + "</style></head>");
            files["OEBPS/c1.xhtml"] = chapter;
        }
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto page = model.image(0);
        int stripes = 0;
        for (int y = 0; y < page.height(); ++y) {
            bool painted = false;
            int runs = 0;
            for (int x = 0; x < page.width(); ++x) {
                const auto pixel = page.pixel(x, y);
                const bool green = qGreen(pixel) > qRed(pixel) + 32;
                if (green && !painted)
                    ++runs;
                painted = green;
            }
            stripes = qMax(stripes, runs);
        }
        require(stripes == (kind == 2 ? 1 : 10), "SVG paint server or stylesheet scope changed");
    }
}

// Measure only the added ink, independently of the shape of the letters.
void checkTextDecorations()
{
    auto render = [](const QByteArray &style, bool vertical, const QByteArray &text = "日本語") {
        auto files = test::engineBook(false, 1, 1);
        auto chapter =
                test::publisherHtml(QByteArray("<p style='margin:2em;line-height:2'><span style='")
                                    + style + "'>" + text + "</span></p>");
        if (vertical)
            chapter.replace("<body>", "<body style='writing-mode:vertical-rl'>");
        files["OEBPS/c1.xhtml"] = chapter;
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        return model.image(0);
    };
    for (bool vertical : { false, true }) {
        const auto plain = render("", vertical);
        auto pixels = [&](const QImage &image, bool blue) {
            QRect bounds;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const auto pixel = image.pixel(x, y);
                    if (pixel != plain.pixel(x, y) && (!blue || qBlue(pixel) > qRed(pixel)))
                        bounds |= QRect(x, y, 1, 1);
                }
            }
            require(!bounds.isEmpty(), "Missing decoration or emphasis color");
            return bounds;
        };
        const QByteArray mark = "-epub-text-emphasis-style:filled circle;"
                                "-epub-text-emphasis-color:blue;-epub-text-emphasis-position:";
        const auto first = pixels(render(mark + "over left", vertical), true);
        const auto second = pixels(render(mark + "under right", vertical), true);
        require(vertical ? first.right() < second.left() : first.bottom() < second.top(),
                "Wrong side for text emphasis");
        require(render(mark + "over left", vertical)
                        != render(
                                "-epub-text-emphasis-style:open circle;"
                                "-epub-text-emphasis-color:blue;-epub-text-emphasis-position:over left",
                                vertical),
                "Open emphasis mark rendered filled");

        // The first and last marks should move apart by the same amount as
        // their letters, including when a Latin word runs down a column.
        auto spans = [&](const QByteArray &spacing) {
            const auto image = render(mark + "over right;text-orientation:sideways;" + spacing,
                                      vertical, "MMMM");
            QRect letters, marks;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const auto pixel = image.pixel(x, y);
                    if (qBlue(pixel) > qRed(pixel) + 32)
                        marks |= QRect(x, y, 1, 1);
                    else if (qRed(pixel) < 128 && qBlue(pixel) < 128)
                        letters |= QRect(x, y, 1, 1);
                }
            }
            require(!letters.isEmpty() && !marks.isEmpty(), "Missing letters or emphasis marks");
            return QPoint(vertical ? letters.height() : letters.width(),
                          vertical ? marks.height() : marks.width());
        };
        const auto growth = spans("letter-spacing:0.25em") - spans("");
        require(growth.x() > 6 && qAbs(growth.x() - growth.y()) <= 2,
                "Emphasis marks did not follow letter spacing");
        if (vertical) {
            const QByteArray rule = "text-decoration:underline;-epub-text-underline-position:";
            const auto left = pixels(render(rule + "left", true), false);
            const auto right = pixels(render(rule + "right", true), false);
            require(left.right() < right.left(), "Both vertical underlines used the same edge");
        }
    }
    // The last line has room below it even without a following paragraph.
    const auto blueDots = [](bool following, int spacing) {
        auto files = test::engineBook(false, 1, 1);
        auto chapter = test::publisherHtml(
                QByteArray("<p style='margin:0'><span style='text-emphasis:dot blue;"
                           "text-emphasis-position:under right'>日本語</span></p>")
                + (following ? "<p style='margin:2em 0'>次</p>" : ""));
        chapter.replace("</head>", "<style>html,body{margin:0;padding:0}</style></head>");
        files["OEBPS/c1.xhtml"] = chapter;
        EngineDocument model(test::readerFonts());
        openPublication(model, files, {},
                        { { "font_face", "Noto Serif CJK JP" },
                          { "font_pixels", 40 },
                          { "line_spacing", spacing },
                          { "line_spacing_version", 1 } });
        const auto image = model.image(0);
        int blue = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                blue += qBlue(image.pixel(x, y)) > qRed(image.pixel(x, y)) + 32;
        return blue;
    };
    for (int spacing : { 150, 125 }) {
        const int control = blueDots(true, spacing), last = blueDots(false, spacing);
        require(control > 0 && last == control,
                qPrintable(QString("Missing final emphasis at %1%: %2 vs %3 blue pixels")
                                   .arg(spacing)
                                   .arg(last)
                                   .arg(control)));
    }
}

// The layout copy changes width while selection and search use the original characters.
void checkFullWidth()
{
    auto render = [](const QByteArray &text, const QByteArray &transform) {
        auto files = test::engineBook(false, 1, 1);
        files["OEBPS/c1.xhtml"] =
                test::publisherHtml("<p style='writing-mode:vertical-rl;text-transform:" + transform
                                    + "'>" + text + "</p>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto image = model.image(0);
        const auto hits = model.searchPage(QString::fromUtf8(text), 0).hits;
        require(hits.size() == 1
                        && model.textRange(hits.first().start, hits.first().end).text
                                == QString::fromUtf8(text),
                "Full-width transform changed the source text");
        return image;
    };
    const auto full = render("123abc", "-epub-fullwidth");
    require(full == render("１２３ａｂｃ", "none") && full != render("123abc", "none"),
            "Full-width digits and letters did not match their Unicode equivalents");
}

// EPUB aliases select the same computed values and render the same vertical text.
void checkEpubStyles()
{
    auto files = test::engineBook(false, 1, 1);
    files["OEBPS/c1.xhtml"] =
            test::publisherHtml("<p style='-epub-word-break: break-all'>break</p>"
                                "<p style='-epub-word-break: keep-all'>keep</p>"
                                "<p style='-epub-word-break: normal'>normal</p>"
                                "<p style='-epub-text-orientation: sideways-right'>日本</p>"
                                "<p style='-epub-text-orientation: sideways'>日本</p>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    auto *doc = ReaderLocationProbe::view(model).getDocument();
    auto *body = doc->nodeFromXPath(U"/body/DocFragment/body");
    require(body && body->getChildCount() == 5, "Missing CSS fixture");
    require(body->getChildNode(0)->getStyle()->word_break == css_wb_break_all
                    && body->getChildNode(1)->getStyle()->word_break == css_wb_keep_all
                    && body->getChildNode(2)->getStyle()->word_break == css_wb_normal,
            "EPUB word break differs from word-break");
    for (int i : { 3, 4 })
        require(body->getChildNode(i)->getStyle()->text_orientation == css_to_sideways,
                "EPUB sideways spelling was ignored");
    const auto render = [&](const QByteArray &orientation) {
        files["OEBPS/c1.xhtml"] =
                test::publisherHtml("<p style='writing-mode:vertical-rl;-epub-text-orientation:"
                                    + orientation + "'>日本語 English</p>");
        EngineDocument reader(test::readerFonts());
        openPublication(reader, files);
        return reader.image(0);
    };
    const auto sideways = render("sideways");
    require(render("sideways-right") == sideways && render("mixed") != sideways,
            "Sideways aliases did not produce the same rotated Japanese glyphs");
}

void checkUnresolvedSpineFallbacks()
{
    auto files = test::engineBook(false, 4, 2);
    auto &opf = files["OEBPS/book.opf"];
    // The original resources contain readable XHTML despite their unrecognized media type.
    const QByteArray fallbackIds[] = { "absent", "c2", "alternate" };
    int chapter = 0;
    for (const auto &fallback : fallbackIds) {
        const auto href = "href=\"c" + QByteArray::number(++chapter) + ".xhtml\"";
        const auto original = href + " media-type=\"application/xhtml+xml\"";
        require(opf.contains(original), "Missing chapter in the fallback fixture manifest");
        opf.replace(original,
                    href + " media-type='application/octet-stream' fallback='" + fallback + "'");
    }
    opf.replace(
            "</manifest>",
            "<item id='alternate' href='alternate.bin' media-type='application/octet-stream' fallback='c3'/></manifest>");
    files["OEBPS/alternate.bin"] = test::publisherHtml("<p>Alternate resource.</p>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto chapters = model.chapters();
    require(chapters.size() == 4, "An unresolved fallback lost a contents entry");
    for (int index = 0; index < chapters.size(); ++index) {
        const auto href = QString("OEBPS/c%1.xhtml").arg(index + 1);
        require(model.spineItems().value(index) == href && model.goTo(chapters[index].position)
                        && model.spineItemOf(model.position()) == index,
                "An unresolved fallback changed the original chapter destination");
    }
}

void checkNcxPageListWithNavContents()
{
    auto files = test::engineBook(false, 2, 3);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("version=\"2.0\"", "version=\"3.0\"");
    opf.replace("</manifest>",
                "<item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' "
                "properties='nav'/></manifest>");
    files["OEBPS/nav.xhtml"] = test::publisherHtml(
            "<nav epub:type='toc'><ol><li><a href='c1.xhtml'>Navigation</a></li></ol></nav>");
    auto &ncx = files["OEBPS/toc.ncx"];
    for (int variant = 0; variant < 3; ++variant) {
        if (variant == 1) {
            ncx.replace("</ncx>",
                        "<pageList><pageTarget type='front' value='14'><navLabel><text>xiv</text>"
                        "</navLabel><content src='c2.xhtml'/></pageTarget></pageList></ncx>");
        }
        if (variant == 2)
            ncx.replace("</navMap>", "<navPoint><navLabel></navMap>");
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto contents = model.chapters();
        require(contents.size() == 1 && contents.first().title == "Navigation",
                "The NCX replaced the EPUB 3 navigation contents");
        const auto pages = model.printedPages();
        if (variant != 0)
            require(pages.size() == 1 && pages.first().title == "xiv"
                            && model.goTo(pages.first().position)
                            && model.spineItemOf(model.position()) == 1,
                    "Missing NCX page target beside EPUB 3 navigation contents");
        else
            require(pages.isEmpty(), "An NCX without a page list supplied printed pages");
    }
}

void checkNavigation(bool epub3)
{
    auto files = test::engineBook(true, 3, 12);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace(
            "</manifest>",
            "<item id='foreign' href='source.bin' media-type='application/octet-stream' fallback='via'/>"
            "<item id='via' href='middle.bin' media-type='application/octet-stream' fallback='c3'/></manifest>");
    opf.replace("idref=\"c3\"", "idref=\"foreign\"");
    // The same XHTML also appears in its own spine slot. Both anchors must survive.
    opf.replace("</spine>", "<itemref idref='c3'/></spine>");
    files["OEBPS/source.bin"] = "foreign";
    files["OEBPS/middle.bin"] = "middle";
    files["OEBPS/label.png"] = files.value("OEBPS/colors.png");
    if (epub3) {
        opf.replace("version=\"2.0\"", "version=\"3.0\"");
        opf.replace(
                "</manifest>",
                "<item id='label' href='label.png' media-type='image/png'/>"
                "<item id='art' href='label.psd' media-type='image/psd' fallback='label'/>"
                "<item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'/></manifest>");
        files["OEBPS/nav.xhtml"] = test::publisherHtml(
                "<nav epub:type='toc'><ol><li><a href='c1.xhtml'> <span><img alt='Map of the coast' src='label.psd'/></span> </a></li>"
                "<li><span><img src='label.png' title='Coastal routes'/></span><ol><li><a href='c2.xhtml'>Passage <img alt='two' src='label.png'/></a></li></ol></li>"
                "<li><a href='c3.xhtml'>Chapter 3<br/>Who wrote <i>Hamlet</i>?</a></li></ol></nav>"
                "<nav epub:type='landmarks z3998:frontmatter'><ol><li><a epub:type='bibliography' href='source.bin#kobo.10.1'>References</a></li></ol></nav>"
                "<nav epub:type='page-list'><ol><li><a href='source.bin#kobo.10.1'>xiv</a></li></ol></nav>");
    } else {
        opf.replace("</package>",
                    "<guide><reference type='text' href='c3.xhtml'/></guide></package>");
        files["OEBPS/toc.ncx"].replace(
                "</ncx>",
                "<pageList><pageTarget type='front' value='14'>"
                "<navLabel><text>xiv</text></navLabel><content src='source.bin#kobo.10.1'/>"
                "</pageTarget></pageList></ncx>");
    }
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    QString error;
    require(model.spineItems().value(2) == "OEBPS/c3.xhtml", "Manifest fallback did not resolve");
    const auto names = model.spineLocationNames();
    require(names.value(2) == "OEBPS/source.bin" && names.value(3) == "OEBPS/c3.xhtml",
            "Shared fallback lost its original spine identity");
    for (int slot : { 2, 3 }) {
        Location start;
        start.href = names[slot];
        const auto position = model.positionOf(start);
        Location restored;
        require(model.spineItemOf(position) == slot && model.locationOf(position, &restored)
                        && restored == start,
                "Shared fallback location did not round trip");
    }
    // Direct spine links must keep their own slot when a later item falls back to it.
    if (!epub3) {
        require(model.mainTextHints().first == "/body/DocFragment[4]",
                "A fallback took the guide destination of a direct spine item");
        auto reverse = files;
        reverse["OEBPS/book.opf"].replace("idref='c3'", "idref='foreign'");
        reverse["OEBPS/book.opf"].replace("idref=\"foreign\"", "idref=\"c3\"");
        EngineDocument direct(test::readerFonts());
        openPublication(direct, reverse);
        require(direct.goTo(direct.chapters().last().position)
                        && direct.spineItemOf(direct.position()) == 2,
                "A later fallback took over a direct NCX destination");
        auto middle = files;
        middle["OEBPS/book.opf"].replace("idref='c3'", "idref='via'");
        middle["OEBPS/toc.ncx"].replace("c3.xhtml", "middle.bin");
        EngineDocument intermediate(test::readerFonts());
        openPublication(intermediate, middle);
        require(intermediate.goTo(intermediate.chapters().last().position)
                        && intermediate.spineItemOf(intermediate.position()) == 3,
                "A fallback chain took over an intermediate item's own spine slot");
    }
    const auto pages = model.printedPages();
    require(pages.size() == 1 && pages.first().title == "xiv", "Publisher label missing");
    require(model.goTo(pages.first().position), "Whole-book print jump failed");
    const auto expected = model.position();
    require(model.spineItemOf(expected) == 2, "Printed page jumped to the wrong chapter");
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    if (epub3) {
        const auto chapter = model.chapters().value(0);
        require(chapter.title == "Map of the coast" && chapter.labelImage == "OEBPS/label.png",
                "Contents lost the image alternative or its text");
        {
            // This illustration appears only in Contents. The reader has no
            // page placeholder to tap after a transient transfer failure.
            int attempts = 0;
            EngineDocument retry(test::readerFonts());
            openPublication(retry, files, [&](const QString &name) {
                return name != chapter.labelImage || ++attempts > 1;
            });
            require(retry.imageAt({}, chapter.labelImage).isNull() && attempts == 1
                            && retry.resourceError().isEmpty(),
                    "A failed Contents image interrupted reading");
            const auto next = retry.imageAt({}, chapter.labelImage);
            require(attempts == 2 && next.size() == QSize(128, 64)
                            && qGreen(next.pixel(1, 1)) == 192,
                    "Reopening a failed Contents image did not retry its transfer");
        }
        const auto preview = model.imageAt({}, chapter.labelImage);
        require(preview.size() == QSize(128, 64) && qGreen(preview.pixel(1, 1)) == 192,
                "Preview showed a placeholder instead of the artwork");
        const auto chapters = model.chapters();
        require(chapters.size() == 4 && chapters[1].title == "Coastal routes"
                        && !chapters[1].labelImage.isEmpty() && chapters[2].title == "Passage two",
                "Image-only grouping heading or mixed text label was lost");
        require(chapters[3].title == "Chapter 3 Who wrote Hamlet?",
                "A line break or italics changed the spacing of a Contents label");
        const auto marks = model.landmarks();
        require(model.mainTextHints().second.startsWith("/body/DocFragment[3]/body[1]/"),
                "The landmark lost its original slot when reading the fallback chapter");
        require(marks.size() == 1 && marks.first().title == "References"
                        && model.goTo(marks.first().position) && model.position() == expected,
                "Landmark lost the destination outside the loaded chapter");
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
    }
    const auto fromChapter = model.printedPages();
    require(fromChapter.size() == 1 && model.goTo(fromChapter.first().position),
            "Cross-chapter print jump failed");
    require(model.position() == expected, "Chapter mode lost the printed page anchor");
    require(model.printedPageLabel(expected) == "xiv", "Printed label at the exact marker");
    require(model.showSpineItems(3, 3, &error), qPrintable(error));
    require(model.printedPageLabel("/body/DocFragment[4]") == "xiv",
            "Hybrid lost the printed label from the preceding unloaded chapter");
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    require(model.printedPageLabel("/body/DocFragment[1]").isEmpty(),
            "A passage before the first marker acquired a printed label");
}

void checkInlinePrintedPages()
{
    auto files = test::engineBook(false, 2, 1);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(
            "<p>Before <span id='p1'>first</span> and <span id='p2'>second</span>.</p>");
    files["OEBPS/toc.ncx"].replace(
            "</ncx>",
            "<pageList><pageTarget><navLabel><text>A-2</text></navLabel><content src='c1.xhtml#p2'/></pageTarget>"
            "<pageTarget><navLabel><text>iv</text></navLabel><content src='c1.xhtml#p1'/></pageTarget></pageList></ncx>");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto markers = model.printedPages();
    require(markers.size() == 2 && model.goTo(markers[1].position), "Missing inline markers");
    const auto first = model.position();
    const int screen = model.page();
    require(model.goTo(markers[0].position) && model.page() == screen,
            "Inline markers should share a screen");
    require(model.printedPageLabel(model.pageStart(screen)).isEmpty()
                    && model.printedPageLabel(first) == "iv"
                    && model.printedPageLabel(model.position()) == "A-2",
            "Passages on the same screen must use their own printed labels");
    QString error;
    require(model.showSpineItems(1, 1, &error), qPrintable(error));
    require(model.printedPageLabel("/body/DocFragment[2]") == "A-2",
            "Use the preceding chapter's last marker in reading order");
    require(model.printedPageLabel("/body/DocFragment[99]").isEmpty()
                    && model.printedPageLabel("/body/DocFragment[2]/missing[42]").isEmpty(),
            "A missing passage cannot inherit a printed label");
}

bool hasSingleSearchHit(EngineDocument &model, const QString &query)
{
    int hits = 0;
    SearchCursor cursor;
    do {
        const auto batch = model.searchText(query, cursor, 2 - hits);
        hits += batch.hits.size();
        if (batch.done)
            return hits == 1;
        cursor = batch.cursor;
    } while (hits < 2);
    return false;
}

class ShortReadingStream final : public LVStreamFragment
{
public:
    ShortReadingStream(LVStreamRef stream, lvsize_t readLimit)
        : LVStreamFragment(stream, 0, stream->GetSize()), readLimit_(readLimit)
    {
    }

    lverror_t Read(void *buffer, lvsize_t count, lvsize_t *bytesRead) override
    {
        return LVStreamFragment::Read(buffer, qMin(count, readLimit_), bytesRead);
    }

private:
    lvsize_t readLimit_;
};

class Utf16TestReader final : public LVTextParser
{
public:
    Utf16TestReader(LVStreamRef stream, bool bigEndian) : LVTextParser(stream, nullptr, false)
    {
        SetCharset(bigEndian ? U"utf-16be" : U"utf-16le");
    }

    using LVTextFileBase::ReadCharFromBuffer;
    using LVTextFileBase::ReadTextBytes;
};

void checkUtf16ReadBoundaries(bool bigEndian)
{
    // A, U+20000, Z. The first stream starts at the supplementary character.
    auto bytes = QByteArray::fromHex(bigEndian ? "0041d840dc00005a" : "410040d800dc5a00");
    for (lvsize_t limit : { 2, 3 }) {
        auto stream = LVCreateMemoryStream(bytes.data() + 2, bytes.size() - 2);
        Utf16TestReader reader(LVStreamRef(new ShortReadingStream(stream, limit)), bigEndian);
        require(reader.ReadCharFromBuffer() == 0x20000 && reader.ReadCharFromBuffer() == U'Z'
                        && reader.ReadCharFromBuffer() == 0,
                "A short stream read must keep the supplementary character and following text");
    }
    for (int byteLimit : { 3, 4, 5 }) {
        Utf16TestReader reader(LVCreateMemoryStream(bytes.data(), bytes.size()), bigEndian);
        lChar32 text[3] = {};
        require(reader.ReadTextBytes(0, byteLimit, text, 3, 0) == 1 && text[0] == U'A',
                "A byte-limited read must stop before a partially included surrogate pair");
        require(reader.ReadCharFromBuffer() == 0x20000 && reader.ReadCharFromBuffer() == U'Z',
                "The bounded read must leave the complete pair and following character unread");
    }
    Utf16TestReader reader(LVCreateMemoryStream(bytes.data(), bytes.size()), bigEndian);
    lChar32 scalar = 0;
    require(reader.ReadTextBytes(2, 6, &scalar, 1, 0) == 1 && scalar == 0x20000
                    && reader.ReadCharFromBuffer() == U'Z',
            "One output slot must consume exactly one supplementary character");

    const auto stream = LVCreateMemoryStream(bytes.data(), bytes.size());
    Utf16TestReader seekReader(LVStreamRef(new ShortReadingStream(stream, 2)), bigEndian);
    require(seekReader.ReadCharFromBuffer() == U'A', "Cannot read the UTF-16 seek fixture");
    seekReader.Reset();
    require(seekReader.ReadTextBytes(2, 4, &scalar, 1, 0) == 1 && scalar == 0x20000,
            "A bounded seek must read both halves of the pair when the stream returns two bytes");
}

void checkPrefixedClosingTags()
{
    for (const auto &tag : { QByteArray("style"), QByteArray("script") }) {
        for (const int remaining : { 10, 513, XML_CHAR_BUFFER_SIZE }) {
            const QByteArray prefix(remaining - 5, 'x');
            const QByteArray name = prefix + ":" + tag;
            QByteArray xml = "<html xmlns='http://www.w3.org/1999/xhtml'><head xmlns:" + prefix
                    + "='http://www.w3.org/1999/xhtml'><" + name + ">";
            // Split the closing tag or make it larger than the entire buffer.
            if (remaining < XML_CHAR_BUFFER_SIZE)
                xml = xml.leftJustified(XML_CHAR_BUFFER_SIZE - remaining);
            xml += "</" + name + "></head><body><p>Kingfisher</p></body></html>";
            EngineDocument engine(test::readerFonts());
            openPublication(engine,
                            test::publisherPackage("en", "Prefixed tags",
                                                   { { "chapter.xhtml", xml } },
                                                   "<itemref idref='chapter.xhtml'/>"));
            require(hasSingleSearchHit(engine, "Kingfisher"),
                    "Text after the prefixed closing tag must remain readable");
        }
    }
}

// The chapter's encoding must not change which Unicode text the reader can find.
void checkUtf16SupplementaryCharacters()
{
    const QString query = QStringLiteral("𠀀🙂");
    // Force another buffer fill after parsing the declaration.
    const auto html = test::publisherHtml("<p>Before " + QByteArray(2 * XML_CHAR_BUFFER_SIZE, ' ')
                                          + query.toUtf8() + " after.</p>");
    for (bool bigEndian : { false, true }) {
        checkUtf16ReadBoundaries(bigEndian);
        for (const auto *encoding : { bigEndian ? "utf-16be" : "utf-16le", "UTF-16" }) {
            const QString chapter = QStringLiteral("<?xml version='1.0' encoding='%1'?>")
                                            .arg(QString::fromLatin1(encoding))
                    + QString::fromUtf8(html);
            QByteArray xml(bigEndian ? "\xfe\xff" : "\xff\xfe", 2);
            for (const QChar unit : chapter) {
                const char high = static_cast<char>(unit.unicode() >> 8);
                const char low = static_cast<char>(unit.unicode() & 0xff);
                xml.append(bigEndian ? high : low);
                xml.append(bigEndian ? low : high);
            }
            const auto files = test::publisherPackage("en", "Supplementary characters",
                                                      { { "chapter.xhtml", xml } },
                                                      "<itemref idref='chapter.xhtml'/>");
            EngineDocument engine(test::readerFonts());
            openPublication(engine, files);
            require(hasSingleSearchHit(engine, query),
                    "Search must find supplementary characters from UTF-16 XHTML");
        }
    }
}

test::BookFiles dtbookFiles()
{
    auto files = test::engineBook(false, 2, 25);
    files["OEBPS/book.opf"].replace(R"(href="c2.xhtml" media-type="application/xhtml+xml")",
                                    R"(href="chapter.xml" media-type="application/x-dtbook+xml")");
    files["OEBPS/toc.ncx"].replace("c2.xhtml", "chapter.xml#harbour");
    files.remove("OEBPS/c2.xhtml");
    return files;
}

void checkDtbookNotes()
{
    auto files = dtbookFiles();
    for (const QByteArray marker :
         { "<a href='#bird'>1</a>", "<noteref idref='#bird'>1</noteref>" }) {
        files["OEBPS/chapter.xml"] =
                "<dtbook xmlns='http://www.daisy.org/z3986/2005/dtbook/' version='2005-3'>"
                "<head/><book><bodymatter><level><hd>Harbour</hd>"
                "<p id='harbour'>The cormorant returns."
                + marker + "</p>"
                + QByteArray("<p>The tide was rising along the sea wall.</p>").repeated(36)
                + "<note id='bird'><p>1. A seabird. <a href='#harbour'>Back</a></p></note>"
                  "</level></bodymatter></book></dtbook>";
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        const auto follow = [&](bool toNote) {
            const auto links = model.pageLinks();
            require(links.size() == 1 && !links.first().rectangles.isEmpty(),
                    ("Missing DTBook tap target for " + marker).constData());
            const auto link = model.linkDetails(links.first().source);
            if (toNote && marker.startsWith("<noteref"))
                require(link.kind == LinkKind::Footnote && link.html.contains("seabird"),
                        "Default taps must preview the DTBook note");
            require(!link.target.isEmpty() && model.goTo(link.target), "Cannot follow DTBook link");
        };
        require(model.chapters().size() == 2 && model.goTo(model.chapters().last().position),
                "Cannot open the DTBook passage");
        const int origin = model.page();
        follow(true);
        require(model.page() > origin && !model.searchPage("seabird", model.page()).hits.isEmpty(),
                "The note marker led to the wrong passage");
        follow(false);
        require(model.page() == origin && !model.searchPage("cormorant", origin).hits.isEmpty(),
                "The note backlink did not return to the original passage");
    }
}

void checkDtbookChapterWindow()
{
    auto files = dtbookFiles();
    files["OEBPS/chapter.xml"] =
            "<dtbook xmlns='http://www.daisy.org/z3986/2005/dtbook/' version='2005-3' xml:lang='en'>"
            "<head/><book><bodymatter><level><hd>Estuary</hd><p>Water.</p>"
            "<level><hd>Harbour</hd><p id='harbour'>The cormorant returns.</p></level>"
            "</level></bodymatter></book></dtbook>";
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    const auto entries = model.chapters();
    require(entries.size() == 2 && model.goTo(entries.last().position),
            "Missing NCX destination in nested DTBook section");
    const auto expected = model.position();
    QString error;
    require(model.spineItemOf(expected) == 1 && model.showSpineItems(0, 0, &error),
            qPrintable(error));
    require(model.goTo(entries.last().position) && model.position() == expected,
            "DTBook fragment changed across chapter windows");
    require(hasSingleSearchHit(model, "cormorant"), "Text in nested DTBook section was lost");
}

// Present the fixture as a seekable archive with a zero-filled gap after mimetype.
class SparseArchive : public QIODevice
{
public:
    SparseArchive(const QByteArray &bytes, qint64 first, qint64 gap)
        : bytes_(bytes), first_(first), gap_(gap)
    {
        open(ReadOnly | Unbuffered);
    }

    qint64 size() const override { return bytes_.size() + gap_; }

protected:
    qint64 readData(char *data, qint64 capacity) override
    {
        const qint64 start = pos();
        const qint64 count = qBound<qint64>(0, size() - start, capacity);
        const qint64 prefix = qBound<qint64>(0, first_ - start, count);
        const qint64 tail = qBound<qint64>(0, first_ + gap_ - start, count);
        if (prefix)
            std::memcpy(data, bytes_.constData() + start, prefix);
        if (tail > prefix)
            std::memset(data + prefix, 0, tail - prefix);
        if (tail < count)
            std::memcpy(data + tail, bytes_.constData() + (start + tail - gap_), count - tail);
        return count;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    const QByteArray &bytes_;
    const qint64 first_;
    const qint64 gap_;
};

void checkLargeArchiveOffsets(QByteArray bytes)
{
    const auto read32 = [&](int p) {
        return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(bytes.constData() + p));
    };
    const auto read64 = [&](int p) {
        return qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(bytes.constData() + p));
    };
    const auto set64 = [&](int p, quint64 value) {
        qToLittleEndian(value, reinterpret_cast<uchar *>(bytes.data() + p));
    };
    const auto set32 = [&](int p, quint32 value) {
        qToLittleEndian(value, reinterpret_cast<uchar *>(bytes.data() + p));
    };
    const int eocd = bytes.size() - 22, locator = eocd - 20, record = int(read64(locator + 8));
    const int directory = int(read64(record + 48));
    const quint64 gap = (quint64(1) << 32) + 7;
    int first = bytes.indexOf("PK\x03\x04", 4);
    require(first > 0, "Missing second ZIP fixture member");
    for (int p = directory; p < record;) {
        const auto read16 = [&](int offset) {
            return qFromLittleEndian<quint16>(
                    reinterpret_cast<const uchar *>(bytes.constData() + offset));
        };
        const int extra = p + 46 + read16(p + 28);
        if (read32(p + 42) == 0xffffffff) {
            require(read16(extra) == 1, "Fixture must place the ZIP64 field first");
            const int at = extra + 4 + 8 * (read32(p + 24) == 0xffffffff)
                    + 8 * (read32(p + 20) == 0xffffffff);
            set64(at, read64(at) + gap);
        } else {
            require(read32(p + 42) == 0, "Only mimetype may use a small offset in this fixture");
        }
        p = extra + read16(p + 30) + read16(p + 32);
    }
    set64(record + 48, gap + directory);
    set64(locator + 8, gap + record);
    set32(eocd + 16, 0xffffffff);
    SparseArchive large(bytes, first, gap);
    QString error;
    Publication publication;
    require(publication.inspect(large, &error), qPrintable(error));
    ZipResource chapter;
    require(chapter.open(large, "chapter.xml") && chapter.next().contains("kingfisher")
                    && chapter.valid() && chapter.finished(),
            "ZIP64 local offset was truncated");
}

class Pixels : public LVImageDecoderCallback
{
public:
    int rows = 0;
    bool reduced = false, offsetFrame = false;

    bool GetRasterTargetSize(int &width, int &height) const override
    {
        width = height = 5;
        return reduced;
    }

    void OnStartDecode(LVImageSource *) override { }

    bool OnLineDecoded(LVImageSource *, int, lUInt32 *row) override
    {
        if (offsetFrame)
            require(row[0] == 0xff000000 && row[2] == 0xde0c08,
                    "Wrong first-frame offset or alpha");
        else
            require(row[0] == 0xde0c08, "Unexpected WebP pixel");
        ++rows;
        return true;
    }

    void OnEndDecode(LVImageSource *, bool errors) override
    {
        require(!errors, "WebP decode failed");
    }
};

class InterlacedGifPixels : public LVImageDecoderCallback
{
public:
    int rows = 0;
    lUInt32 pixels[5][4]{};

    void OnStartDecode(LVImageSource *) override { }

    bool OnLineDecoded(LVImageSource *source, int y, lUInt32 *row) override
    {
        require(y >= 0 && y < 5 && y < source->GetHeight() && source->GetWidth() == 4,
                "GIF decoder emitted a row outside the screen");
        require((rows & (1 << y)) == 0, "GIF decoder emitted the same row twice");
        rows |= 1 << y;
        for (int x = 0; x < 4; ++x)
            pixels[y][x] = row[x];
        return true;
    }

    void OnEndDecode(LVImageSource *, bool errors) override
    {
        require(!errors, "Interlaced GIF decode failed");
    }
};

void checkInterlacedGifRows()
{
    const auto check = [](const char *hex, int height, int left, int top, int width,
                          lUInt32 lastColor = 0x0000ff) {
        auto bytes = QByteArray::fromHex(hex);
        auto source =
                LVCreateStreamImageSource(LVCreateMemoryStream(bytes.data(), bytes.size(), false));
        require(!source.isNull() && source->GetWidth() == 4 && source->GetHeight() == height,
                "Interlaced GIF dimensions changed");
        InterlacedGifPixels actual;
        require(source->Decode(&actual) && actual.rows == (1 << height) - 1,
                "Interlaced GIF did not emit every row");
        const lUInt32 stripes[] = { 0xff0000, 0x00ff00, lastColor };
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < 4; ++x) {
                const bool inFrame = y >= top && y < top + 3 && x >= left && x < left + width;
                const auto expected = inFrame ? stripes[y - top] : 0x112233;
                require(actual.pixels[y][x] == expected,
                        "Interlaced GIF row colors are out of order");
            }
        }
    };
    // A three-row interlaced frame stores its red, blue and green rows in that order.
    check("47494638396104000300810000112233ff000000ff000000ff2c000000000400030040020a0cc3301cc77114455105003b",
          3, 0, 0, 4);
    check("47494638396104000500810000112233ff000000ff000000ff2c01000100020003004002050cc3711455003b",
          5, 1, 1, 2);
    // The logical screen uses the global palette even when the frame has its own.
    check("47494638396104000500810000112233ff000000ff000000ff2c0100010002000300c1"
          "abcdefff000000ff000000ff02050cc3711455003b",
          5, 1, 1, 2);
    // Local index zero is red. Its global counterpart is the background color.
    check("47494638396104000500810000112233ff000000ff000000ff2c0100010002000300c0"
          "ff000000ff0002050441100c53003b",
          5, 1, 1, 2, 0xff0000);
}

// Fills the stack below the caller with one byte value.
__attribute__((noinline)) void paintStack(unsigned char value)
{
    volatile unsigned char area[256 * 1024];
    for (size_t offset = 0; offset < sizeof area; ++offset)
        area[offset] = value;
}

// Malformed GIF data must be rejected or decoded in part, without access outside its buffers.
// The instrumented engine build reports such an access; see Desktop memory checks.
void checkMalformedGifs()
{
    struct Rows : LVImageDecoderCallback
    {
        QList<lUInt32> first;

        void OnStartDecode(LVImageSource *) override { }

        bool OnLineDecoded(LVImageSource *source, int y, lUInt32 *row) override
        {
            for (int x = 0; y == 0 && x < source->GetWidth(); ++x)
                first.append(row[x]);
            return true;
        }

        void OnEndDecode(LVImageSource *, bool) override { }
    };

    QList<lUInt32> firstRow;
    const auto decodes = [&firstRow](const QByteArray &bytes) {
        // The stream owns an exact copy, so nothing readable follows the last byte.
        auto source = LVCreateStreamImageSource(
                LVCreateMemoryStream(const_cast<char *>(bytes.constData()), bytes.size(), true));
        require(!source.isNull(), "The malformed GIF fixture needs a valid header");
        Rows rows;
        const bool decoded = source->Decode(&rows);
        firstRow = rows.first;
        return decoded;
    };
    // A 4 x 3 screen with four global colors and one frame. Its code size is byte 35, and
    // one data block of ten bytes follows.
    const auto valid = QByteArray::fromHex(
            "47494638396104000300810000112233ff000000ff000000ff2c000000000400030040020a0cc3301cc7711445"
            "5105003b");
    require(valid.size() == 49 && valid[35] == 2 && valid[36] == 10 && decodes(valid),
            "The GIF fixture changed");
    // Codes have at most 12 bits, so the code size is at most 11.
    for (const int codeSize : { 12, 20, 255 }) {
        auto gif = valid;
        gif[35] = char(codeSize);
        require(!decodes(gif), "A GIF with an LZW code size above 11 must be rejected");
    }
    // The data block ends at the end of the file, with no terminator after it.
    require(decodes(valid.left(47)), "A GIF without a block terminator lost its complete data");
    // An extension introducer is the last byte of the file.
    const auto comment = QByteArray::fromHex("21fe0b") + QByteArray(11, 'x') + QByteArray(1, '\0');
    require(!decodes(valid.left(25) + comment + "!"),
            "A GIF that ends inside an extension has no frame");
    // The first data code is the next free code: clear (4), 6, end (5). The decoder has no
    // table entry for it yet, so the pixels must not depend on what the stack held before.
    const auto unsetCode = QByteArray::fromHex("47494638396104000300810000112233ff000000ff000000ff"
                                               "2c00000000040003000002027401003b");
    QList<QList<lUInt32>> rows;
    for (const int fill : { 0x00, 0xff, 0x10 }) {
        paintStack(uchar(fill));
        decodes(unsetCode);
        rows.append(firstRow);
    }
    require(rows[0] == rows[1] && rows[1] == rows[2],
            "A GIF code without a table entry decoded to whatever the stack held");
}

int paintedChapter(EngineDocument &model, const QByteArray &body)
{
    auto files = test::engineBook(false, 2, 2);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(body);
    openPublication(model, files);
    for (int page = 0; page < model.pages(); ++page)
        require(!model.image(page).isNull(), "Cannot paint a page of the limit fixture");
    return model.pages();
}

// A ZIP archive with one member of this text, deflated as stored blocks.
QByteArray storedZip(const QByteArray &name, const QByteArray &text, bool wideSizes)
{
    quint32 crc = 0xffffffffu;
    for (const char c : text) {
        crc ^= uchar(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    crc = ~crc;
    QByteArray packed;
    for (int at = 0; at < text.size();) {
        const int length = qMin(65535, int(text.size()) - at);
        packed.append(char(at + length >= text.size() ? 1 : 0));
        packed.append(char(length & 0xff)).append(char(length >> 8));
        packed.append(char(~length & 0xff)).append(char((~length >> 8) & 0xff));
        packed.append(text.mid(at, length));
        at += length;
    }
    const auto le16 = [](QByteArray &bytes, quint32 value) {
        bytes.append(char(value & 0xff)).append(char((value >> 8) & 0xff));
    };
    const auto le32 = [&](QByteArray &bytes, quint32 value) {
        le16(bytes, value & 0xffff);
        le16(bytes, value >> 16);
    };
    QByteArray local, central;
    le32(local, 0x04034b50);
    const quint32 version = wideSizes ? 45u : 20u;
    for (const quint32 field : { version, 0u, 8u, 0u, 0x21u })
        le16(local, field);
    le32(central, 0x02014b50);
    for (const quint32 field : { version, version, 0u, 8u, 0u, 0x21u })
        le16(central, field);
    for (auto *record : { &local, &central }) {
        le32(*record, crc);
        le32(*record, wideSizes ? 0xffffffffu : quint32(packed.size()));
        le32(*record, wideSizes ? 0xffffffffu : quint32(text.size()));
        le16(*record, name.size());
        le16(*record, wideSizes ? 20 : 0);
    }
    for (int field = 0; field < 3; ++field)
        le16(central, 0);
    le32(central, 0);
    le32(central, 0);
    QByteArray extra;
    if (wideSizes) {
        // Small entries may use ZIP64 sizes with an ordinary end record.
        le16(extra, 1);
        le16(extra, 16);
        le32(extra, text.size());
        le32(extra, 0);
        le32(extra, packed.size());
        le32(extra, 0);
    }
    auto zip = local + name + extra + packed;
    const quint32 directory = quint32(zip.size());
    central += name + extra;
    zip += central;
    le32(zip, 0x06054b50);
    for (const quint32 field : { 0u, 0u, 1u, 1u })
        le16(zip, field);
    le32(zip, central.size());
    le32(zip, directory);
    le16(zip, 0);
    return zip;
}

// A forward seek in a deflated ZIP member must land on the requested byte, also when the
// target lies after the bytes that are already decoded.
void checkZipStreamSeek(bool wideSizes)
{
    QByteArray text(40000, '\0');
    for (int at = 0; at < text.size(); ++at)
        text[at] = char('a' + at % 26);
    // A signature inside the payload must not replace the real end record.
    text.replace(2048, 4, QByteArray::fromHex("504b0506"));
    auto zip = storedZip("big.txt", text, wideSizes);
    auto archive = LVOpenArchieve(LVCreateMemoryStream(zip.data(), zip.size(), false, LVOM_READ));
    require(!archive.isNull(), "The engine did not open the ZIP fixture");
    auto stream = archive->OpenStream(U"big.txt", LVOM_READ);
    require(!stream.isNull(), "The engine did not open the deflated member");
    char buffer[10] = {};
    lvsize_t read = 0;
    require(stream->Read(buffer, 10, &read) == LVERR_OK && read == 10
                    && QByteArray(buffer, 10) == text.left(10),
            "Cannot read the start of the deflated member");
    for (const int target : { 16384 + 10, 30000, 39990 }) {
        lvpos_t position = 0;
        require(stream->Seek(target, LVSEEK_SET, &position) == LVERR_OK && int(position) == target
                        && stream->Read(buffer, 10, &read) == LVERR_OK && read == 10
                        && QByteArray(buffer, 10) == text.mid(target, 10),
                "A forward seek in a deflated member read the wrong bytes");
    }
}

// An obfuscated font is deflated data. A member that inflates past the embedded font limit
// must not be inflated in full.
void checkObfuscatedFontLimit()
{
    const int megabytes = 17;
    const auto compressed = qCompress(QByteArray(megabytes * 1024 * 1024, '\0'), 9);
    // qCompress adds a 4-byte length and a zlib wrapper around the raw deflate data.
    auto font = compressed.mid(6, compressed.size() - 10);
    const auto key = QCryptographicHash::hash("kobalt-publisher-en", QCryptographicHash::Sha1);
    for (int at = 0; at < qMin(1040, int(font.size())); ++at)
        font[at] = char(uchar(font[at]) ^ uchar(key[at % 20]));
    auto files = test::publisherPackage(
            "en", "Font inflate",
            { { "c.xhtml", test::publisherHtml("<p style='font-family:Large'>Some text.</p>") },
              { "font.ttf", font } },
            "<itemref idref=\"c.xhtml\"/>");
    files["c.xhtml"].replace(
            "<head>", "<head><style>@font-face{font-family:Large;src:url(font.ttf)}</style>");
    files["META-INF/encryption.xml"] =
            "<encryption xmlns='urn:oasis:names:tc:opendocument:xmlns:container' "
            "xmlns:enc='http://www.w3.org/2001/04/xmlenc#'><enc:EncryptedData>"
            "<enc:EncryptionMethod Algorithm='http://www.idpf.org/2008/embedding'/><enc:CipherData>"
            "<enc:CipherReference URI='font.ttf'/></enc:CipherData></enc:EncryptedData></encryption>";
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    auto stream = ReaderLocationProbe::view(model).getDocument()->getContainer()->OpenStream(
            U"font.ttf", LVOM_READ);
    require(!stream.isNull(), "The engine container did not open the font");
    const auto data = stream->GetData();
    require(data.isNull() || data->length() <= 16 * 1024 * 1024,
            "A font that inflates past the embedded font limit was inflated in full");
}

// Sizes and markup that a book file controls must not crash the layout or hide the chapter.
void checkHostileSvgAndMathml()
{
    // The longest row of mid grey pixels on any page, which only a filled shape makes.
    int greyRun = 0;
    const auto pagesAndBlanks = [&greyRun](const QByteArray &body, const QByteArray &svg = {}) {
        greyRun = 0;
        auto files = test::engineBook(false, 2, 2);
        files["OEBPS/c1.xhtml"] = test::publisherHtml(body);
        if (!svg.isEmpty())
            files["OEBPS/huge.svg"] = svg;
        EngineDocument model(test::readerFonts());
        openPublication(model, files);
        int blank = 0;
        for (int page = 0; page < model.pages(); ++page) {
            const auto image = model.image(page);
            require(!image.isNull(), "Cannot paint a page of the hostile fixture");
            bool ink = false;
            for (int y = 0; y < image.height(); ++y) {
                int run = 0;
                for (int x = 0; x < image.width(); ++x) {
                    const int grey = qGray(image.pixel(x, y));
                    ink = ink || grey < 200;
                    run = grey > 110 && grey < 160 ? run + 1 : 0;
                    greyRun = qMax(greyRun, run);
                }
            }
            blank += !ink;
        }
        return qMakePair(model.pages(), blank);
    };
    const auto plain = pagesAndBlanks("<p>Inline map</p><p>After</p>");
    // The intrinsic size times the render density does not fit 32 bits.
    for (const char *size : { "40000000", "100000000", "5000000000", "1000000000000" }) {
        pagesAndBlanks("<p>Before <img src=\"huge.svg\"/> after.</p>",
                       QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"") + size
                               + "\" height=\"" + size
                               + "\"><rect width=\"10\" height=\"10\"/></svg>");
    }
    // A map in projected metres, with a viewBox and no size.
    const auto map = pagesAndBlanks(
            "<p>Inline map</p><svg xmlns=\"http://www.w3.org/2000/svg\" "
            "viewBox=\"0 0 20037508 10018754\"><rect x=\"1000000\" y=\"1000000\" width=\"5000000\" "
            "height=\"3000000\" fill=\"#888\"/></svg><p>After</p>");
    require(map.first <= plain.first + 1 && map.second == plain.second,
            "An SVG with a large viewBox added blank pages");
    // The map fits the column width with its 2:1 shape, so its rectangle is about a quarter
    // of that width.
    require(greyRun > 100, "An SVG with a large viewBox was not drawn at the column width");
    // Script elements without children, and a string with an empty quote.
    for (const char *math :
         { "<msup/>", "<msub></msub>", "<msub> </msub>", "<mmultiscripts></mmultiscripts>",
           "<munderover accent=\"true\"></munderover>", "<munder/>", "<ms lquote=\"\">text</ms>",
           "<ms rquote=\"\">text</ms>", "<ms lquote=\"\" rquote=\"\">te\"xt</ms>" }) {
        pagesAndBlanks(QByteArray("<p>A <math xmlns=\"http://www.w3.org/1998/Math/MathML\">") + math
                       + "</math> b.</p>");
    }
    // Scripts nested past the element depth limit leave the innermost one empty.
    pagesAndBlanks("<p><math xmlns=\"http://www.w3.org/1998/Math/MathML\">"
                   + QByteArray("<msup><mi>x</mi>").repeated(40) + "<mi>y</mi>"
                   + QByteArray("</msup>").repeated(40) + "</math></p>");
}

// Element, attribute and namespace names share a 16-bit id space whose top values are reserved.
// A document with more names than ids must still open, and a new name must not take a built-in id.
void checkNameIdLimits()
{
    QByteArray body;
    // Element ids run out inside this loop. Attribute ids run out in the next one, so one of
    // its names would take the id of `style` on a paragraph with text.
    for (int name = 0; name < 65100; ++name) {
        const auto number = QByteArray::number(name);
        body += "<e" + number + (name < 65000 ? " a" + number + "=''/>" : QByteArray("/>"));
    }
    for (int name = 0; name < 60; ++name) {
        const auto number = QByteArray::number(name);
        body += "<x" + number + "><p w" + number + "='color:#ff0000'>Paragraph zebra" + number
                + ".</p></x" + number + ">";
    }
    EngineDocument model(test::readerFonts());
    const int pages = paintedChapter(model, body);
    require(pages > 0 && hasSingleSearchHit(model, "zebra59"),
            "A chapter with more element names than ids lost its text");
    int red = 0;
    for (int page = 0; page < pages; ++page) {
        const auto image = model.image(page);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const auto pixel = image.pixel(x, y);
                red += qRed(pixel) > 200 && qGreen(pixel) < 60 && qBlue(pixel) < 60;
            }
    }
    require(red == 0, "A new attribute name was read as the style attribute");
}

// Runs work on a thread whose stack has this size and a guard page below it. Returns the bytes
// of stack that the work used. Running out of stack stops the test at the guard page.
size_t stackUsedBy(size_t bytes, const std::function<void()> &work)
{
    const size_t page = size_t(sysconf(_SC_PAGESIZE));
    bytes = (bytes + page - 1) / page * page;
    void *mapping =
            mmap(nullptr, bytes + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    require(mapping != MAP_FAILED && mprotect(mapping, page, PROT_NONE) == 0,
            "Cannot map a guarded thread stack");
    auto *stack = static_cast<unsigned char *>(mapping) + page;
    std::memset(stack, 0xA5, bytes);
    pthread_attr_t attributes;
    pthread_t thread;
    const auto run = [](void *argument) -> void * {
        (*static_cast<const std::function<void()> *>(argument))();
        return nullptr;
    };
    require(pthread_attr_init(&attributes) == 0
                    && pthread_attr_setstack(&attributes, stack, bytes) == 0
                    && pthread_create(&thread, &attributes, run,
                                      const_cast<std::function<void()> *>(&work))
                            == 0
                    && pthread_join(thread, nullptr) == 0,
            "Cannot run on a guarded thread stack");
    pthread_attr_destroy(&attributes);
    size_t untouched = 0;
    while (untouched < bytes && stack[untouched] == 0xA5)
        ++untouched;
    munmap(mapping, bytes + page);
    return bytes - untouched;
}

// The stack of a secondary thread on macOS. AddressSanitizer makes every stack frame several
// times larger.
size_t secondaryStack()
{
#if defined(__SANITIZE_ADDRESS__)
    return 8 * 1024 * 1024;
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
    return 8 * 1024 * 1024;
#  else
    return 512 * 1024;
#  endif
#else
    return 512 * 1024;
#endif
}

// A range that starts at a text node without an offset has the rectangles of offset 0. Only an
// instrumented engine reports the read before the text.
void checkOffsetlessRangeStart()
{
    EngineDocument model(test::readerFonts());
    openPublication(model, test::engineBook(false, 2, 4));
    require(model.go(0), "Cannot show page 1");
    const QString node = "/body[1]/DocFragment[1]/body[1]/p[1]/span[1]/text()[1]";
    const auto end = model.pageStart(1);
    const auto expected = model.rangeRects(node + ".0", end);
    require(!expected.isEmpty(), "The range from offset 0 has no rectangles");
    require(model.rangeRects(node, end) == expected,
            "A range start without an offset changed the rectangles");
    require(model.pageRangeRects(0, { { node, end } }).value(0) == expected,
            "A page range start without an offset changed the rectangles");
    require(model.annotationGeometry(node, end).rectangles
                    == model.annotationGeometry(node + ".0", end).rectangles,
            "An annotation start without an offset changed the rectangles");
}

// A long run of spine items without pages, or a window beyond the spine, does not open one
// window per spine item. Turns in both directions cross the run on a secondary thread's stack.
void checkEmptySpineRun()
{
    // Spine item 0 and the last one have text. The ones between have none.
    const int empty = 300;
    auto files = test::engineBook(false, empty + 2, 3);
    for (int i = 2; i <= empty + 1; ++i)
        files[QString("OEBPS/c%1.xhtml").arg(i)] = test::publisherHtml("");
    QMap<QString, qint64> sizes;
    for (auto it = files.cbegin(); it != files.cend(); ++it)
        sizes[it.key()] = it.value().size();
    const auto source = std::make_shared<ResourceCache>(
            files.keys(),
            [files](const QString &name, const ResourceCache::Sink &sink, QString *) {
                const auto bytes = files.value(name);
                return sink(bytes.constData(), bytes.size());
            },
            std::make_shared<std::atomic_bool>(false));
    const auto open = [&](EngineDocument &model, int item) {
        model.setChapterSlices(25);
        const QJsonObject window{ { "koblaze_first_spine_item", item },
                                  { "koblaze_last_spine_item", item } };
        QString error;
        require(model.openResources(source, sizes, { 600, 800 }, window, &error),
                qPrintable(error));
        require(model.bookFraction() >= 0, "The book did not open as a chapter window");
    };
    const auto item = [](EngineDocument &model) { return model.spineItemOf(model.position()); };
    stackUsedBy(secondaryStack(), [&] {
        EngineDocument model(test::readerFonts());
        // The first spine item of the run widens forward to the text after it.
        open(model, 1);
        require(model.pages() > 0 && item(model) == empty + 1,
                "A window in a run of empty spine items did not reach the text after it");
        // Back across the run, to the end of the first spine item.
        require(model.turnInWindow(-1) && item(model) == 0,
                "A turn back did not cross a run of empty spine items");
        // And forward again.
        while (item(model) == 0)
            require(model.turnInWindow(1), "A turn forward stopped before a run of empty items");
        require(item(model) == empty + 1, "A turn forward did not cross a run of empty items");

        // A window that starts beyond the spine is refused. The shown window stays.
        QString error;
        const auto shown = model.position();
        require(!model.showSpineItems(empty + 1500, empty + 1500, &error) && !error.isEmpty(),
                "A window beyond the spine was not refused");
        require(!model.showSpineItems(empty + 1500, empty + 1, &error),
                "A window that ends before it starts was not refused");
        require(model.position() == shown && model.pages() > 0,
                "A refused window changed the shown one");
        require(!model.goTo(QString("/body/DocFragment[%1]/body/p[1]/text().0").arg(empty + 1500)),
                "A position beyond the spine was accepted");

        // Without an opening result to report a fallback, opening a window beyond the spine is
        // refused too.
        EngineDocument far(test::readerFonts());
        far.setChapterSlices(25);
        const QJsonObject beyond{ { "koblaze_first_spine_item", empty + 1500 },
                                  { "koblaze_last_spine_item", empty + 1500 } };
        require(!far.openResources(source, sizes, { 600, 800 }, beyond, &error) && !error.isEmpty(),
                "Opening a window beyond the spine was not refused");
    });
}

// Layout visits the element tree with one call per level. A chapter nested deeper than the
// parser's limit must lay out on a stack as small as a secondary thread has on macOS, and
// search must still find the text that ended up in the deepest element.
// KOBALT_NESTING_PROBE=<depth> prints the stack used at that depth instead.
void checkNestingDepth()
{
    const struct
    {
        const char *name;
        const char *open;
        const char *close;
        const char *before = "";
        const char *after = "";
        bool reachable = true;
    } shapes[]{
        { "div", "<div>", "</div>" },
        { "span", "<span>", "</span>" },
        { "list", "<ol><li>", "</li></ol>" },
        // The limit falls on the cell, the row or the table. Only a cell holds text.
        { "table", "<table><tr><td>", "</td></tr></table>" },
        { "table after one div", "<table><tr><td>", "</td></tr></table>", "<div>", "</div>" },
        { "table after two divs", "<table><tr><td>", "</td></tr></table>", "<div><div>",
          "</div></div>" },
        // Layout wraps each of these in a box of its own, which doubles the depth.
        // Search does not reach their deepest text.
        { "float", "<div style='float:left'>", "</div>", "", "", false },
        { "inline-block", "<span style='display:inline-block'>", "</span>", "", "", false }
    };

    const int probe = qEnvironmentVariableIntValue("KOBALT_NESTING_PROBE");
    const size_t smallStack = secondaryStack();
    for (const auto &shape : shapes) {
        const int depth = probe > 0 ? probe : 10000;
        const auto body = shape.before + QByteArray(shape.open).repeated(depth) + "Deepest quagga."
                + QByteArray(shape.close).repeated(depth) + shape.after
                + "<p>After the nesting.</p>";
        bool kept = false;
        bool found = false;
        const auto used = stackUsedBy(probe > 0 ? 256 * 1024 * 1024 : smallStack, [&] {
            EngineDocument model(test::readerFonts());
            kept = paintedChapter(model, body) > 0 && hasSingleSearchHit(model, "nesting");
            found = hasSingleSearchHit(model, "quagga");
        });
        std::fprintf(stderr, "nesting %s at depth %d: %zu KiB of stack, deepest text %s\n",
                     shape.name, depth, used / 1024, found ? "found" : "not found");
        require(kept, "The text after a deeply nested block was lost");
        require(probe > 0 || found || !shape.reachable,
                "Search did not find the text of the deepest element");
    }
}

void checkSvgAlpha()
{
    struct Pixels : LVImageDecoderCallback
    {
        int rows = 0;

        void OnStartDecode(LVImageSource *) override { }

        bool OnLineDecoded(LVImageSource *source, int, lUInt32 *row) override
        {
            require(source->GetWidth() == 3 && row[0] == 0x00123456 && row[2] == 0xff000000,
                    "SVG opaque color or transparent background changed");
            require((row[1] & 0x00ffffff) == 0x00ff0000
                            && ((row[1] >> 24) == 127 || (row[1] >> 24) == 128),
                    "SVG translucent red needs straight RGB and inverted alpha");
            ++rows;
            return true;
        }

        void OnEndDecode(LVImageSource *, bool errors) override
        {
            require(!errors, "SVG decode failed");
        }
    } pixels;

    QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' width='3' height='1'>"
                     "<rect width='1' height='1' fill='#123456'/>"
                     "<rect x='1' width='1' height='1' fill='red' fill-opacity='0.5'/></svg>";
    auto source = LVCreateStreamImageSource(LVCreateMemoryStream(svg.data(), svg.size(), false));
    require(!source.isNull() && source->Decode(&pixels) && pixels.rows == 1, "Missing SVG pixels");
}

// Check still and animated AVIF and JPEG XL images through layout and raster decoding.
void checkEpubImages()
{
    const auto images = test::epubImages();
    auto largeAvif = images.value("art.avif");
    const auto dimensions = largeAvif.indexOf("ispe");
    require(dimensions > 0, "Missing AVIF dimensions");
    largeAvif.replace(dimensions + 8, 8, QByteArray::fromHex("0000100100001000"));
    // Two 16 x 16 frames on a 4097 x 4096 canvas. The pixel budget applies
    // to the entire canvas even when the first frame covers only a corner.
    const auto largeJxl = QByteArray::fromBase64(
            "AAAADEpYTCANCocKAAAAFGZ0eXBqeGwgAAAAAGp4bCAAAABCanhscAAAAAD/Cvp/CAAKmgDAmgiAAAAABBAAkgEA"
            "eABLGIsVANSIF4OkC4gA0Eng3eLfT0F0xZWQ+YdApwMAAAA7anhscIAAAAEIgAAAAAQQAJIFAIgASxiLFQAcEC/G"
            "eJG8C4gAoEZcAKBA5I8BIOwfJwzR+hCnAA==");
    require(inspectImageHeader(largeAvif).action == ImageHeader::Replace
                    && inspectImageHeader(largeJxl).action == ImageHeader::Replace,
            "The image header exceeded the pixel budget");
    for (auto it = images.cbegin(); it != images.cend(); ++it) {
        auto bytes = it.value();
        const auto header = inspectImageHeader(bytes);
        require(header.action == ImageHeader::Keep && header.size == QSize(16, 16)
                        && imageFileName(it.key().toUpper()),
                "Missing AVIF or JPEG XL layout dimensions");
        require(inspectImageHeader(bytes.left(8)).action == ImageHeader::More
                        || inspectImageHeader(bytes.left(8)).size == header.size,
                "A short image header bypassed deferred loading");
        auto source =
                LVCreateStreamImageSource(LVCreateMemoryStream(bytes.data(), bytes.size(), false));

        struct Pixels : LVImageDecoderCallback
        {
            int rows = 0;

            void OnStartDecode(LVImageSource *) override { }

            bool OnLineDecoded(LVImageSource *, int, lUInt32 *row) override
            {
                require(row[0] == 0x00ff0000 && row[15] == 0x7fff0000,
                        "Expected a red first frame with straight, inverted alpha");
                ++rows;
                return true;
            }

            void OnEndDecode(LVImageSource *, bool errors) override
            {
                require(!errors, "Image decode failed");
            }
        } pixels;

        require(!source.isNull() && source->GetWidth() == 16 && source->GetHeight() == 16
                        && source->Decode(&pixels) && pixels.rows == 16,
                "Missing AVIF or JPEG XL rows");
        bool stopped = false;
        koblazeSetCancelCheck([](void *) { return true; }, nullptr);
        try {
            source->Decode(&pixels);
        } catch (const KoblazeRenderCancelled &) {
            stopped = true;
        }
        koblazeSetCancelCheck(nullptr, nullptr);
        require(stopped && pixels.rows == 16, "Cancelled image still emitted rows");
        if (it.key().startsWith("art.")) {
            auto truncated = bytes.chopped(2);
            auto broken = LVCreateStreamImageSource(
                    LVCreateMemoryStream(truncated.data(), truncated.size(), false));
            require(!broken.isNull() && broken->GetWidth() == 16 && !broken->Decode(&pixels),
                    "Layout needs only the header, drawing needs complete pixels");
        }

        EngineDocument model(test::readerFonts());
        openPublication(model, test::imageBook(it.key(), bytes, true));
        const auto page = model.image(0);
        bool red = false;
        for (int y = 0; y < page.height() && !red; ++y)
            for (int x = 0; x < page.width() && !red; ++x) {
                const auto pixel = page.pixel(x, y);
                red = qRed(pixel) > 200 && qGreen(pixel) < 30 && qBlue(pixel) < 30;
            }
        require(red, "Missing AVIF or JPEG XL illustration on page");
        const auto blended = [&](const QImage &image) {
            return image.size() == header.size && image.pixel(2, 2) == qRgb(255, 0, 0)
                    && qGreen(image.pixel(14, 2)) >= 126 && qGreen(image.pixel(14, 2)) <= 128;
        };
        require(blended(model.imageAt({}, it.key())),
                "The image viewer lost the original size, color or alpha");
        require(blended(model.coverImage(header.size)),
                "The book cover lost the original size, color or alpha");
    }
}

void checkCodecs()
{
    checkSvgAlpha();
    // A solid 20 x 20 red image and a two-glyph TrueType font with a triangular A.
    auto image = QByteArray::fromBase64("UklGRh4AAABXRUJQVlA4TBEAAAAvE8AEAAdQhnoXof+BiOh/AAA=");
    require(inspectImageHeader(image).size == QSize(20, 20), "Missing WebP layout dimensions");
    auto source =
            LVCreateStreamImageSource(LVCreateMemoryStream(image.data(), image.size(), false));
    Pixels pixels;
    require(!source.isNull() && source->Decode(&pixels) && pixels.rows == 20,
            "WebP pixels missing");

    Pixels thumbnail;
    thumbnail.reduced = true;
    require(source->Decode(&thumbnail) && thumbnail.rows == 5 && source->GetWidth() == 20,
            "WebP thumbnail allocated the original raster or changed layout dimensions");

    auto animated = QByteArray::fromBase64(
            "UklGRlYAAABXRUJQVlA4WAoAAAACAAAAHQAAEwAAQU5JTQYAAAAAAAAAAABBTk1GKgAAAAEAAAAAABMAABMAAGQAAABWUDhMEQAAAC8TwAQAB1CGeheh/4GI6H8AAA==");
    auto firstFrame = LVCreateStreamImageSource(
            LVCreateMemoryStream(animated.data(), animated.size(), false));
    Pixels canvas;
    canvas.offsetFrame = true;
    require(!firstFrame.isNull() && firstFrame->Decode(&canvas) && canvas.rows == 20,
            "Animated WebP first frame did not render");
    auto oversized = animated;
    oversized[24] = oversized[25] = char(0xff);
    require(inspectImageHeader(oversized).action == ImageHeader::Replace,
            "Oversized WebP was admitted");

    // Two valid solid WebP images encoded with cwebp. Probe only the dimensions,
    // as layout does before asking the decoder to allocate a raster.
    const auto webpSource = [](const char *encoded) {
        auto bytes = QByteArray::fromBase64(encoded);
        return LVCreateStreamImageSource(LVCreateMemoryStream(bytes.data(), bytes.size(), true));
    };
    auto atLimit = webpSource("UklGRhwAAABXRUJQVlA4TA8AAAAv/8//AwdQxIj+ByKi/wEA");
    require(!atLimit.isNull() && atLimit->GetWidth() == 4096 && atLimit->GetHeight() == 4096,
            "The WebP decoder rejected a valid image at its pixel limit");
    require(webpSource("UklGRhwAAABXRUJQVlA4TA8AAAAvAND/AwdQxIj+ByKi/wEA").isNull(),
            "The WebP decoder admitted a 4097 by 4096 image above its pixel limit");

    auto font = QByteArray::fromBase64(
            "d09GMgABAAAAAAFQAAoAAAAAAtQAAAEIAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAABmAANAoYNQE2AiQDBgsGAAQgBY"
            "FGByYbNALIBIJa0z0IgopiUAiSS45YAQoZVed5fKfGtsJU/9Q5/SB+EIhVciUNsC3qfETDgY6GMGtXxkqeSvJA0qYl"
            "XB73R5RcixdMaNxEkNoFxbU+fQkOqxJQeUGU2Auiu55G137fMOLZ+FquS5h6I5OaJpKubArl8FzYp7ntUgiPr7Xe7q"
            "6n9W9V6k9Xv4mf7wTsmdyRO9MsKYhV2Kjhhlxjpyp3PshY3tXt1pTnS6eN+MDMlIkErlfVEguu7JsJvsDVNgpCpDWR"
            "uBm8N5NmPrjafz4OT84fb++uj5fHp3dX+9etaMwCPjHgin2eOSbMhHMeueWOa45ZKvWUGDcYGbFzBWyRP4BxWhwA");
    const auto fontStream = [&font] {
        return LVCreateMemoryStream(font.data(), font.size(), false);
    };
    FT_Library library = nullptr;
    require(!FT_Init_FreeType(&library), "FreeType unavailable");
    blaze::EmbeddedFontCache cache(LVFontManager::MaxEmbeddedFontBytes);
    auto bytes = cache.read(library, lString8("face"), fontStream(), font.size());
    require(!bytes.isNull() && bytes->get()[0] == 0, "WOFF2 did not reconstruct an SFNT");
    const auto reconstructedSize = bytes->length();
    require(reconstructedSize > font.size() + 1, "Fixture needs room between the two sizes");
    blaze::EmbeddedFontCache atSize(reconstructedSize);
    const auto exact = atSize.read(library, lString8("face"), fontStream(), font.size());
    require(!exact.isNull() && exact->length() == reconstructedSize,
            "The cache rejected a reconstructed font exactly at its limit");
    blaze::EmbeddedFontCache belowSize(reconstructedSize - 1);
    require(belowSize.read(library, lString8("face"), fontStream(), font.size()).isNull(),
            "The cache accepted a reconstructed font over its limit");
    require(cache.read(library, lString8("face"), fontStream(), font.size()).get() == bytes.get(),
            "A second font size reconstructed the WOFF2 again");
    FT_Face face = nullptr;
    require(!FT_New_Memory_Face(library, bytes->get(), bytes->length(), 0, &face)
                    && FT_Get_Char_Index(face, 'A'),
            "Decoded font is missing its glyph");
    FT_Done_Face(face);
    FT_Done_FreeType(library);

    auto files = test::publisherPackage(
            "en", "Codec fixture",
            { { "c.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                "@font-face{font-family:Fixture;src:url(face.woff2)}p{font-family:Fixture}"
                "</style></head><body><p>AAAA</p><img src='cover.webp'/></body></html>" },
              { "face.woff2", font },
              { "cover.webp", image } },
            "<itemref idref='c.xhtml'/>");
    files["book.opf"].replace("face.woff2\" media-type=\"font/ttf",
                              "face.woff2\" media-type=\"font/woff2");
    files["book.opf"].replace("cover.webp\" media-type=\"font/ttf",
                              "cover.webp\" media-type=\"image/webp");
    EngineDocument model(test::readerFonts());
    openPublication(model, files);
    require(model.embeddedFontCount() == 1 && !model.image(0).isNull(),
            "EPUB with WOFF2 publisher font and WebP illustration did not render");
}
} // namespace

namespace {
// Entity declarations that Qt 5.2 could expand without a limit are refused.
bool entitiesRefused(const QByteArray &doctype)
{
    QXmlStreamReader xml(doctype + "<html/>");
    while (!xml.atEnd())
        if (xml.readNext() == QXmlStreamReader::DTD)
            return unsafeEntities(xml);
    return false;
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("KOBALT_NESTING_PROBE")) {
        checkNestingDepth();
        return 0;
    }
    checkCondensedFamily();
    checkRepeatedBodyMatter();
    checkNarrativeBoundaries();
    require(!entitiesRefused(
                    "<!DOCTYPE html [<!ENTITY nbsp \"&#160;\"><!ENTITY mdash \"&#x2014;\">]>"),
            "Short character entities are refused");
    require(entitiesRefused("<!DOCTYPE html [<!ENTITY a \"&#38;b;\">]>"),
            "An entity that starts another reference is accepted");
    require(entitiesRefused("<!DOCTYPE html [<!ENTITY a \"x\"><!ENTITY b \"&a;&a;\">]>"),
            "Nested entities are accepted");
    require(entitiesRefused("<!DOCTYPE html [<!ENTITY a \"0123456789abcdefg\">]>"),
            "A long entity is accepted");
    // This independent ZIP writer fixture has ZIP64 member sizes, offsets, end record and locator.
    QFile fixture(QFileInfo(QString::fromUtf8(__FILE__))
                          .dir()
                          .filePath("../../fixtures/zip64-dtbook.epub"));
    require(fixture.open(QIODevice::ReadOnly), "Missing ZIP64 fixture");
    const auto bytes = fixture.readAll();
    QString error;
    Publication publication;
    require(publication.inspect(bytes, &error) && publication.zip64(), qPrintable(error));
    EngineDocument book(test::readerFonts());
    require(book.open(bytes, { 600, 800 }, {}, &error), qPrintable(error));
    require(hasSingleSearchHit(book, "kingfisher"), "DTBook paragraph lost");
    const auto links = book.chapters();
    require(links.size() == 1 && links.first().title == "The passage"
                    && book.goTo(links.first().position),
            "DTBook NCX anchor lost");
    checkLargeArchiveOffsets(bytes);
    auto broken = bytes;
    broken[broken.size() - 22 - 20 + 8] = char(0xff);
    require(!publication.inspect(broken, &error), "Invalid ZIP64 locator admitted");
    for (int i = 1; i < argc; ++i) {
        // Optional independent fixtures nav-non-text_img and nav-non-text_img_title from W3C.
        QFile input(QString::fromLocal8Bit(argv[i]));
        require(input.open(QIODevice::ReadOnly), "Missing W3C navigation fixture");
        EngineDocument conformance(test::readerFonts());
        require(conformance.open(input.readAll(), { 600, 800 }, {}, &error), qPrintable(error));
        const auto toc = conformance.chapters();
        require(toc.size() == 2 && toc[0].title == "Start page"
                        && toc[1].title
                                == QString::fromUtf8("Description of the Abbey of Sénanque"),
                "W3C non-text navigation labels");
        for (int j = 0; j < 2; ++j)
            require(conformance.goTo(toc[j].position)
                            && conformance.spineItemOf(conformance.position()) == j,
                    "W3C TOC navigation target");
    }
    auto hidden = test::engineBook(false, 2, 10);
    hidden["OEBPS/c1.xhtml"].replace("</body>",
                                     "<span style='display:none' id='lastMarker'>8</span></body>");
    hidden["OEBPS/toc.ncx"].replace(
            "</ncx>",
            "<pageList><pageTarget type='normal' value='8'><navLabel><text>8</text></navLabel><content src='c1.xhtml#lastMarker'/></pageTarget></pageList></ncx>");
    EngineDocument markers(test::readerFonts());
    openPublication(markers, hidden);
    for (int mode = 0; mode < 2; ++mode) {
        if (mode)
            require(markers.showSpineItems(0, 0, &error), qPrintable(error));
        const auto pages = markers.printedPages();
        require(pages.size() == 1 && markers.goTo(pages.first().position)
                        && markers.spineItemOf(markers.position()) == 0,
                "Trailing hidden page marker left its chapter");
    }
    ResourceCache optional(
            { "missing", "present" },
            [](const QString &name, const ResourceCache::Sink &sink, QString *) {
                return name == "present" && sink("ok", 2);
            },
            std::make_shared<std::atomic_bool>(false));
    require(optional.readOptional("missing", 8192).isEmpty()
                    && optional.readBounded("present", 8) == "ok",
            "Optional chapter probe blocked another member");
    checkPrefixedClosingTags();
    checkInlinePrintedPages();
    checkDtbookChapterWindow();
    checkDtbookNotes();
    checkCodecs();
    checkInterlacedGifRows();
    checkMalformedGifs();
    checkZipStreamSeek(false);
    checkZipStreamSeek(true);
    checkObfuscatedFontLimit();
    checkHostileSvgAndMathml();
    checkNameIdLimits();
    checkNestingDepth();
    checkEmptySpineRun();
    checkOffsetlessRangeStart();
    checkUtf16SupplementaryCharacters();
    checkHeadStylesheets();
    checkChapterImageWrappers();
    checkChapterImageReuse();
    checkDeferredChapterImages();
    checkChapterImageProbeLimit();
    checkChapterGlossary();
    checkUnloadedMainTextRange();
    checkBoundaryScanAcrossChapterMode();
    checkSavedMainTextHints();
    checkSavedMainTextBoundaries();
    checkBoxedMainTextBoundaries();
    checkRepeatedChapters();
    checkPackageSelection();
    checkChapterRecovery();
    checkRecoveryBoundaries();
    checkSharedFallbackPriority(false);
    checkSharedFallbackPriority(true);
    checkSpineImageWrapper();
    checkScriptedFallback();
    checkForeignChapterFallback();
    checkRecoveryDiagnostics();
    checkInlineImageScheme();
    checkImageAlternatives();
    checkDecodedChapterDirectory();
    checkEpubStyles();
    checkContentLanguage();
    checkFullWidth();
    checkSvgPaint();
    checkTextDecorations();
    checkPackageDirection();
    checkEpubImages();
    checkUnresolvedSpineFallbacks();
    checkNcxPageListWithNavContents();
    checkNavigation(false);
    checkNavigation(true);
    return 0;
}
