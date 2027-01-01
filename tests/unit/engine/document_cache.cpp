#include "book_fixtures.h"
#include "../publication/zip_fixture.h"
#include "check.h"
#include "page_checksum.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/document_cache.h"
#include "engine/chapter_cache.h"
#include "publication/book_provider.h"
#include "publication/whole_book_memory.h"
#include "publication/local_resources.h"
#include "support/qt_compat.h"
#include "storage/reader_storage.h"
#include "storage/bookmark_store.h"
#include "storage/highlight_store.h"
#include "storage/record_writer.h"
#include <fb2def.h>
#include <lvtinydom.h>
#include <lvfntman.h>
#include <lvstream.h>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>
#include <functional>
#include <new>
#include <utility>

using kobalt::test::samePixels;

namespace kobalt {
// Give a saved document another parser key without changing the publication,
// rendering policy or contents. The engine still has to find it in the index.
struct DocumentCacheProbe
{
    // Write the last page format before columnShift. Let the usual cache writer
    // compress and checksum the block alongside a real parsed document.
    static void legacyPages(EngineDocument &book)
    {
        struct PageBuffer : lxmlDocBase
        {
            static auto member() { return &PageBuffer::_pagesData; }
        };

        auto *doc = book.engine_->getDocument();
        doc->getProps()->setString("kobalt.rendering.policy", lString32(U"old"));
        auto &buf = doc->*PageBuffer::member();
        buf.reset();
        buf.putMagic("PageList");
        const int start = buf.pos();
        buf << lUInt32(1) << lUInt32(0) << lUInt16(100) << lUInt8(0) << lUInt16(0) << lUInt8(0);
        for (int i = 0; i < 6; ++i)
            buf << lUInt16(0);
        buf.putMagic("PageList");
        buf.putCRC(buf.pos() - start);
        require(!buf.error(), "Cannot write legacy pages");
    }

    lString32 name;
    lUInt32 checksum;

    DocumentCacheProbe(const EngineDocument &book, int format)
        : name(Utf8ToUnicode(book.cacheFingerprint_.constData())),
          checksum(book.parsedBookChecksum(format))
    {
    }

    void rekey(const QString &directory) const
    {
        const QDir folder(directory);
        const auto files = folder.entryList({ "*.cr3" }, QDir::Files);
        require(files.size() == 1, "Expected a single cache file to rekey");
        auto path = Utf8ToUnicode(folder.filePath(files.first()).toUtf8().constData());
        DocumentCacheScope cache(directory);
        require(cache.enabled() && !ldomDocCache::koblazeIndexed(name, checksum, 0)
                        && ldomDocCache::renameExisting(name, checksum, 0, path)
                        && ldomDocCache::koblazeIndexed(name, checksum, 0),
                "Could not move the test document to another parser key");
    }
};
} // namespace kobalt

namespace {
void standaloneTextLayout()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "Create standalone layout fixtures");
    QStringList missing;
    const auto render = [&](const QString &name, const QByteArray &text, const QString &mode,
                            const QString &opening = {}) {
        BookRequest request{ directory.filePath(name) };
        QFile file(request.path);
        require(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(),
                "Write fixture");
        file.close();
        BookInspection inspection;
        QString error;
        auto endpoint =
                BookProviders::builtIn().resolve(request)->open(request, &inspection, &error);
        require(bool(endpoint), qPrintable(error));
        auto factory = endpoint->resources(std::make_shared<SourceLease>());
        const auto sizes = inspection.publication.sizes();
        EngineDocument book(test::readerFonts());
        require(book.openResources(factory(sizes, {}, {}), sizes, QSize(320, 480),
                                   { { "hyphenation", mode } }, &error),
                qPrintable(error));
        if (!opening.isEmpty()) {
            require(book.title() == "Notes" && book.author().isEmpty(), "TXT guessed metadata");
            while (!book.prepareSearch()) { }
            if (book.searchText(opening, {}, 1).hits.isEmpty())
                missing.append(opening);
        }
        return std::make_pair(book.pages(), book.image(0));
    };
    render("Notes.txt",
           "First paragraph " + QByteArray(74, 'a') + "\n\n"
                   + (QByteArray(90, 'b') + "\n\n").repeated(9),
           "off", "First paragraph");
    const QByteArray punctuation = "Literal-\n---\n===\nEnd";
    for (const auto &literal : { "Literal-", "---", "===" })
        render("Notes.txt", punctuation, "off", literal);
    render("Notes.txt", "1. Introduction\n\nA note.", "off", "Introduction");
    render("Notes.txt", "Иван Петров. Заметки о поездке\n\nДень первый.", "off", "Петров");
    render("Notes.txt",
           "The Project Gutenberg Etext of Example, by Jane Doe\nImportant header text\n*END* marker\nBody paragraph.",
           "off", "Important header");
    require(missing.isEmpty(), qPrintable("TXT lost " + missing.join(", ")));
    const auto prose =
            QByteArray("extraordinary internationalization representation ").repeated(60);
    for (const auto &name : { QString("Notes.txt"), QString("Notes.fb2") }) {
        const auto text = name.endsWith(".txt")
                ? prose
                : "<FictionBook><description><title-info><lang>en</lang></title-info></description>"
                  "<body><section><p>"
                        + prose + "</p></section></body></FictionBook>";
        const auto off = render(name, text, "off");
        const auto automatic = render(name, text, "auto");
        const auto on = render(name, text, "on");
        require(off.first == automatic.first && samePixels(off.second, automatic.second),
                qPrintable("Automatic hyphenation changed unstyled " + name));
        require(off.first != on.first || !samePixels(off.second, on.second),
                qPrintable("Explicit hyphenation had no effect on " + name));
    }
}

void standaloneBooks()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "Create document cache");
    for (const QString &name :
         { QString("reading.fb2"), QString("reading.FB2.Zip"), QString("reading.txt"),
           QString("short.txt"), QString("covered.fb2") }) {
        const bool fb2 = name.contains(".fb2", Qt::CaseInsensitive);
        const bool shortText = name == "short.txt";
        BookRequest request{ directory.filePath(name) };
        request.cacheDirectory = directory.path();
        const auto *provider = BookProviders::builtIn().resolve(request);
        require(provider, "Resolve standalone book");
        QByteArray text = fb2
                ? "<FictionBook><description><title-info><author><first-name>Іван</first-name>"
                  "<last-name>Франко</last-name></author><book-title>Ліс</book-title><lang>uk</lang>"
                  "<annotation><p> </p></annotation></title-info></description>"
                  "<body><title><p/></title><section><title><p>Початок</p></title>"
                        + QByteArray("<p>Їжак і ґанок. В лесу растёт ёлка.</p>").repeated(800)
                        + "</section><section><title><p/></title><section><title><p>Кінець</p></title>"
                          "<p>Край.</p></section></section><section><p>Додаток.</p></section></body></FictionBook>"
                : QByteArray("<html><body>Literal markup</body></html>\n\n")
                        + QByteArray("Шлях C:\\notes\\text.txt\n").repeated(12)
                        + QByteArray("Їжак і ґанок. В лесу растёт ёлка.\n\n").repeated(800);
        if (name == "reading.fb2")
            text.replace("<body><title><p/></title>",
                         "<body><title><p> Початок </p></title><annotation><p/></annotation>"
                         "<section><title><p/></title><section>")
                    .replace("</body>", "</section></section></body>");
        if (name == "reading.FB2.Zip")
            text.replace(
                        "<body><title><p/></title>",
                        "<body><title><p/></title><section><title><p>Частина</p></title><section><title><p/></title>")
                    .replace("</body>", "</section></section></body>");
        const bool covered = name == "covered.fb2";
        QImage firstPage;
        if (covered) {
            QImage cover(24, 36, QImage::Format_RGB32);
            cover.fill(Qt::red);
            QBuffer png;
            require(png.open(QIODevice::WriteOnly) && cover.save(&png, "PNG"), "Encode FB2 cover");
            text.replace("<FictionBook>", "<FictionBook xmlns:l='http://www.w3.org/1999/xlink'>")
                    .replace("<lang>", "<coverpage><image l:href='#cover.png'/></coverpage><lang>")
                    .replace("</FictionBook>",
                             "<binary id='cover.png' content-type='image/png'>"
                                     + png.data().toBase64() + "</binary></FictionBook>");
        }
        // Cross Blaze's automatic swap threshold without adding pages to render.
        if (fb2)
            text.insert(text.indexOf("<body>"), "<!--" + QByteArray(1100 * 1024, 'x') + "-->");
        if (name.endsWith(".Zip"))
            text = test::zipFixture::zip({ { "Книга.fb2", text } }, {}, true);
        if (shortText)
            text = "Ї";
        QFile file(request.path);
        require(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(), "Write book");
        file.close();
        QString position;
        std::unique_ptr<DocumentCacheProbe> legacy;
        QString start, end;
        for (int pass = 0; pass < (covered || name == "reading.fb2" ? 3 : 2); ++pass) {
            if (pass == 2 && covered)
                setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
            else if (pass == 2)
                legacy->rekey(directory.path());
            BookInspection inspection;
            QString error;
            auto endpoint = provider->open(request, &inspection, &error);
            require(bool(endpoint), qPrintable(error));
            auto factory = endpoint->resources(std::make_shared<SourceLease>());
            const auto &publication = inspection.publication;
            auto resources = factory(publication.sizes(), {}, {});
            EngineDocument document(test::readerFonts());
            document.setDocumentCache(directory.path(), publication.fingerprint(), provider->id,
                                      inspection.size);
            require(document.openResources(resources, publication.sizes(), QSize(600, 800),
                                           { { "position", position } }, &error),
                    qPrintable(error));
            if (covered && pass == 2) {
                require(document.position().contains("/DocFragment")
                                && document.pagesOf({ start }).value(0, -1) == document.page()
                                && !document.pageRangeRects(document.page(), { { start, end } })
                                            .value(0)
                                            .isEmpty(),
                        "Restore standalone highlight after switching to chapters");
                setMemorySampleProvider({});
                break;
            }
            if (shortText) {
                while (!document.prepareSearch()) { }
                require(document.pages() == 1 && !document.searchText("Ї", {}, 5).hits.isEmpty(),
                        "Short Cyrillic note");
                break;
            }
            require(document.pages() > 1, "Standalone book did not paginate");
            require(document.title() == (fb2 ? "Ліс" : "reading"),
                    qPrintable("Wrong title: " + document.title()));
            if (fb2) {
                require(document.author().contains("Франко"), "Missing FB2 author");
                const auto chapters = document.chapters();
                const int nested = name.endsWith(".Zip") ? 1 : 0;
                require(chapters.size() == 2 + nested && chapters[nested].title == "Початок"
                                && chapters[nested].depth == nested
                                && chapters.last().title == "Кінець"
                                && chapters.last().depth == nested,
                        "FB2 section titles did not reach Contents");
            }
            while (!document.prepareSearch()) { }
            if (covered) {
                const auto embedded = document.coverImage(QSize(120, 160));
                require(embedded.size() == QSize(24, 36) && qRed(embedded.pixel(0, 0)) > 240
                                && qGreen(embedded.pixel(0, 0)) < 10,
                        "Missing embedded FB2 cover");
                if (!pass)
                    firstPage = document.image(0);
                else
                    require(!firstPage.isNull() && samePixels(firstPage, document.image(0)),
                            "FB2 cover page changed after restore");
            } else if (fb2)
                require(document.searchPage("Початок", 0).hits.size() == 1
                                && (!name.endsWith(".Zip")
                                    || !document.searchPage("Частина", 0).hits.isEmpty())
                                && !document.searchPage("ґанок", 0).hits.isEmpty()
                                && !document.searchText("Додаток", {}, 1).hits.isEmpty(),
                        "FB2 opening split across pages or unnamed section lost");
            require(!document.searchText("ґанок", {}, 5).hits.isEmpty(), "Missing Ukrainian text");
            require(!document.searchText("ёлка", {}, 5).hits.isEmpty(), "Missing Russian text");
            if (!fb2)
                require(!document.searchText("<html>", {}, 5).hits.isEmpty()
                                && !document.searchText("Шлях", {}, 5).hits.isEmpty()
                                && !document.searchText("C:\\notes\\text.txt", {}, 5)
                                            .hits.isEmpty(),
                        "Lost literal markup or Windows paths in UTF-8 TXT");
            if (pass > 0) {
                require(document.openedFromCache() == (pass == 1),
                        qPrintable("Unexpected document cache result for " + name));
                // Format 6 used automatic hyphenation.
                if (pass == 1 && name == "reading.fb2")
                    legacy = std::make_unique<DocumentCacheProbe>(document, 6);
                require(document.page() > 0, "Lost standalone position");
                if (covered) {
                    // A quick close saved the parsed book before the idle word count.
                    const auto counts = document.wordCounts();
                    EngineDocument fresh(test::readerFonts());
                    require(fresh.openResources(factory(publication.sizes(), {}, {}),
                                                publication.sizes(), QSize(600, 800), {}, &error),
                            qPrintable(error));
                    const auto expected = fresh.wordCounts();
                    require(!counts.cached && counts.total == expected.total
                                    && expected.chapters.size() == 2
                                    && expected.chapters.last().words > 0
                                    && counts.chapters.size() == expected.chapters.size(),
                            "Count both FB2 sections after reopening");
                    for (int i = 0; i < counts.chapters.size(); ++i)
                        require(counts.chapters[i].words == expected.chapters[i].words
                                        && counts.chapters[i].firstWord
                                                == expected.chapters[i].firstWord,
                                "FB2 chapter counts and offsets after reopening");
                }
            } else {
                position = document.pageStart(document.pages() / 2);
                require(document.goTo(position) && document.page() > 0,
                        "Navigate in standalone book");
                if (covered) {
                    const auto hit = document.searchPage("ґанок", document.page()).hits.value(0);
                    start = hit.start;
                    end = hit.end;
                    require(!start.isEmpty() && !end.isEmpty(), "Capture standalone highlight");
                }
                require(document.saveDocumentCache(), "Write standalone cache");
                EngineDocument preview(test::readerFonts());
                require(preview.openPreview(document, QSize(800, 600), &error, {}),
                        qPrintable(error));
                require(preview.page() > 0, "Standalone preview lost its passage");
            }
        }
    }
}

void fictionContinuations()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "Create a FictionBook continuation fixture");
    const auto xml = QByteArray("<FictionBook><description><title-info><lang>nl</lang>"
                                "</title-info></description><body xml:lang='de'><section>"
                                "<p>Start <emphasis>before</emphasis> ")
            + QByteArray("\"word\" ").repeated(1000) + "quotedmark "
            + QByteArray("word ").repeated(2100) + "beforebreak "
            + QByteArray("\"word\" &amp; ").repeated(2600) + QByteArray("word ").repeated(1250)
            + "two   spaces\n  afterbreak " + QByteArray("word ").repeated(4884) + "further "
            + "<emphasis xml:lang='fr'>target</emphasis> ending</p></section>" + "<section><p>"
            + QByteArray("&quot;word&quot; ").repeated(1000) + "entitymark "
            + QByteArray("word ").repeated(13000) + "</p></section>" + "<section><p>"
            + QByteArray("\"word\" ").repeated(1000)
            + "literalmark <emphasis>x</emphasis> inlinemark " + QByteArray("word ").repeated(13000)
            + "lastmark</p></section>"
              "<section><title><p>Part two</p></title><section>"
              "<title><p>Chapter one</p><p>The lighthouse at dawn</p></title>"
              "<epigraph><p>The tide is turning.</p><p>Follow the <emphasis>morning star</emphasis>.</p></epigraph>"
              "<cite><p>We could see the horizon.</p></cite>"
              "<poem><stanza><v>A seagull flew above the bay.</v></stanza>"
              "<stanza><v>Over the waves.</v><v>Homeward bound.</v></stanza></poem>"
              "<p>As our boat reached the harbour we saw the village.</p>"
            + QByteArray("<p>They waited on the shore while the crew brought the boat in.</p>")
                      .repeated(8000)
            + "</section></section></body></FictionBook>";
    BookRequest request{ directory.filePath("long.fb2") };
    request.cacheDirectory = directory.filePath("cache");
    int conversions = 0;
    request.chapterCache = [&](const QString &dir, const QByteArray &digest,
                               const QString &temporary, qint64 size) {
        if (!temporary.isEmpty())
            ++conversions;
        return chapterCacheFile(dir, digest, temporary, size);
    };
    QFile file(request.path);
    require(file.open(QIODevice::WriteOnly) && file.write(xml) == xml.size(),
            "Write a long FictionBook paragraph");
    file.close();
    auto provider = BookProviders::builtIn().resolve(request);
    auto standalone = request;
    standalone.chapterCache = {};
    BookInspection original;
    QString error;
    auto source = provider->open(standalone, &original, &error);
    require(bool(source), qPrintable(error));
    auto sizes = original.publication.sizes();
    EngineDocument old(test::readerFonts());
    require(old.openResources(source->resources(std::make_shared<SourceLease>())(sizes, {}, {}),
                              sizes, QSize(600, 800), {}, &error),
            qPrintable(error));
    while (!old.prepareSearch()) { }
    const auto saved = old.position();
    require(saved.startsWith("/FictionBook[1]/"), "Start in standalone FictionBook");
    request.savedPosition = [saved](const QByteArray &) { return saved; };
    // A lower available-memory sample puts this book over the standalone
    // budget even with an existing position. Reopen the same conversion twice.
    setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
    require(documentByteBudget() >= 128 * 1024 && xml.size() > documentByteBudget(),
            "Choose streaming conversion on the constrained reader");
    for (int pass = 0; pass < 2; ++pass) {
        BookInspection inspection;
        auto opened = provider->open(request, &inspection, nullptr);
        require(opened && conversions == 1 && inspection.providerCacheKey == "fb2:chapters:4",
                "Reuse the conversion with language and inline continuation data");
        auto resources = opened->resources(std::make_shared<SourceLease>())(
                inspection.publication.sizes(), {}, {});
        const auto limit = ResourceCache::budgetBytes;
        const auto chapters = inspection.publication.sizes().keys().filter(".xhtml");
        require(chapters.size() > 1, "Split the long FictionBook paragraph across chapters");
        QByteArray chapter;
        for (const auto &name : chapters.mid(1)) {
            chapter = resources->readBounded(name, limit);
            if (chapter.contains("target"))
                break;
        }
        require(resources->readBounded("book.opf", limit).contains("<dc:language>nl</dc:language>")
                        && chapter.contains("<p lang=\"de\">")
                        && chapter.contains("<em lang=\"fr\">target</em>"),
                "Preserve the book, inherited and inline languages across a paragraph split");
        EngineDocument converted(test::readerFonts());
        require(converted.openResources(resources, inspection.publication.sizes(), QSize(600, 800),
                                        {}, &error),
                qPrintable(error));
        for (const auto &word :
             { "quotedmark", "beforebreak", "afterbreak", "further", "target", "ending",
               "entitymark", "literalmark", "inlinemark", "lastmark", "lighthouse", "tide",
               "morning star", "horizon", "seagull", "Homeward", "harbour" }) {
            const auto hits = old.searchText(word, {}, 2).hits;
            require(hits.size() == 1, "Locate a unique standalone FictionBook word");
            const auto &hit = hits.first();
            require(converted.goTo(hit.start)
                            && converted.textRange(hit.start, hit.end, true).text == word,
                    "A standalone highlight changed text across the chapter split");
        }
    }
    setMemorySampleProvider({});
}

void fictionWindows()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "Create FictionBook folder");
    QByteArray png;
    QBuffer buffer(&png);
    QImage cover(120, 80, QImage::Format_RGB32);
    cover.fill(Qt::darkRed);
    require(buffer.open(QIODevice::WriteOnly) && cover.save(&buffer, "PNG"), "Embedded image");
    QByteArray xml =
            "<FictionBook xmlns:l='http://www.w3.org/1999/xlink'><description><title-info>"
            "<book-title>Лес</book-title><coverpage><image l:href='#sun'/></coverpage></title-info></description>"
            "<body><title><p>Лес</p></title><section><section><title><p>Лес</p></title>"
            "<section><title><p>Рассвет <a type='note' l:href='#n'>[1]</a></p></title><p>Солнце вышло из-за туч. <a type='note' l:href='#c'>[2]</a></p>"
            "<image l:href='#sun'/></section></section></section><section><title><p>Дорога</p></title>"
            "<p>По дороге шли люди.</p><p><emphasis>К вечеру</emphasis></p></section><section><title><p>Вечер</p></title>";
    xml += QByteArray("<p>В саду тихо шумели деревья. Дорога вела к реке.</p>").repeated(26000);
    xml += "<table><tr><th rowspan='2'>Port</th><th colspan='2'>Arrivals</th></tr>"
           "<tr><th>Morning</th><th>Evening</th></tr>"
           "<tr><td rowspan='2'>Ostend</td><td>Five</td><td>Seven</td></tr>"
           "<tr><td colspan='2'>Closed</td></tr></table>";
    xml += "</section></body><body name='notes'><title><p>Примечания</p></title><section id='n'><title><p>1</p></title>"
           "<p>Утренний свет.</p></section></body>"
           "<body name='comments'><title><p>Комментарии</p></title><section id='c'><title><p>2</p></title>"
           "<p>Послесловие.</p></section></body><binary content-type='image/png' id='sun'>"
            + png.toBase64() + "</binary></FictionBook>";
    setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
    for (bool zipped : { false, true }) {
        const QString name = zipped ? "novel.fb2.zip" : "novel.fb2";
        BookRequest request{ directory.filePath(name) };
        request.cacheDirectory = directory.filePath("cache");
        int conversions = 0;
        QString cached;
        request.chapterCache = [&](const QString &dir, const QByteArray &digest,
                                   const QString &temporary, qint64 size) {
            if (!temporary.isEmpty())
                ++conversions;
            cached = chapterCacheFile(dir, digest, temporary, size);
            return cached;
        };
        auto provider = BookProviders::builtIn().resolve(request);
        auto bytes = zipped ? test::zipFixture::zip({ { "novel.fb2", xml } }, {}, true) : xml;
        QFile file(request.path);
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
                "Write FictionBook");
        file.close();
        require(file.open(QIODevice::ReadOnly), "Read FictionBook");
        const auto shelf = provider->preview(file, name, QSize(120, 160));
        file.close();
        require(shelf.result == BookPreview::Result::Ok && shelf.title == "Лес"
                        && !shelf.cover.isNull()
                        && shelf.fingerprint == Publication::document(name, xml).fingerprint(),
                "Stream FictionBook metadata");
        QString position;
        QImage second, middle;
        const QString legacy = "/FictionBook[1]/body[1]/section[3]/p[13000]/text()[1].5";
        for (int pass = 0; pass < 3; ++pass) {
            BookInspection inspection;
            QString error;
            auto opened = provider->open(request, &inspection, &error);
            require(opened && inspection.publication.fingerprint() == shelf.fingerprint,
                    "Streamed document identity");
            require(conversions == 1 && QFileInfo::exists(cached),
                    "Reuse the persisted FictionBook without another conversion");
            const auto sizes = inspection.publication.sizes();
            auto lease = std::make_shared<SourceLease>();
            auto resources = opened->resources(lease)(sizes, {}, {});
            bool spans = false;
            for (const auto &chapter : sizes.keys()) {
                if (!chapter.endsWith(".xhtml"))
                    continue;
                const auto html = resources->readBounded(chapter, 512 * 1024);
                if (html.contains("<table")) {
                    spans = html.contains("<th rowspan=\"2\">Port</th>")
                            && html.contains("<th colspan=\"2\">Arrivals</th>")
                            && html.contains("<td rowspan=\"2\">Ostend</td>")
                            && html.contains("<td colspan=\"2\">Closed</td>");
                    break;
                }
            }
            require(spans, "Keep FictionBook table spans on conversion and reopen");
            EngineDocument book(test::readerFonts());
            require(book.openResources(resources, sizes, QSize(600, 800),
                                       { { "position", position } }, &error),
                    qPrintable(error));
            require(book.partOfBook() && book.title() == "Лес",
                    "Expected a FictionBook chapter window");
            const QString italic = "/FictionBook[1]/body[1]/section[2]/p[2]/emphasis[1]/text()[1].";
            if (pass == 1)
                require(!book.pageRangeRects(book.page(), { { italic + "2", italic + "6" } })
                                 .value(0)
                                 .isEmpty(),
                        "Resolve legacy italic text");
            if (pass == 2) {
                require(samePixels(middle, book.image(book.page())),
                        "Reopen at a legacy paragraph");
                break;
            }
            if (pass) {
                require(book.position() == position && samePixels(second, book.image(book.page())),
                        "Resume second chapter");
                position = legacy;
                continue;
            }
            const auto chapters = book.chapters();
            require(chapters.size() == 6 && chapters[0].title == "Лес"
                            && chapters[2].title == "Дорога" && chapters[4].title == "Примечания"
                            && chapters[5].title == "Комментарии",
                    "FictionBook navigation");
            auto first = book.image(book.page());
            bool illustration = false;
            for (int y = 0; y < first.height() && !illustration; y += 8)
                for (int x = 0; x < first.width(); x += 8)
                    illustration |= first.pixelColor(x, y) == QColor(Qt::darkRed);
            require(illustration && !book.coverImage(QSize(120, 160)).isNull(),
                    "FictionBook cover");
            require(book.pageLinks().isEmpty() && book.turnInWindow(1), "Turn past opening cover");
            first = book.image(book.page());
            require(book.searchPage("Лес", book.page()).hits.size() == 1
                            && !book.searchPage("Солнце", book.page()).hits.isEmpty(),
                    "Keep one book title together with the first nested chapter");
            const auto links = book.pageLinks();
            require(links.size() == 2, "FictionBook heading and paragraph note links");
            const auto note = book.linkDetails(links.first().source);
            require(note.kind == LinkKind::Footnote && !note.target.isEmpty()
                            && note.html.contains("Утренний свет"),
                    qPrintable("FictionBook note text: " + note.html));
            const auto comment = book.linkDetails(links.last().source);
            require(comment.kind == LinkKind::Footnote && comment.html.contains("Послесловие"),
                    "FictionBook endnote text");
            const auto firstChapter = book.spineItemOf(book.position());
            require(book.turnInWindow(1), "Turn past the first chapter text");
            const bool separateImage = book.spineItemOf(book.position()) == firstChapter;
            if (separateImage)
                require(book.turnInWindow(1), "Turn past the illustration");
            position = book.position();
            second = book.image(book.page());
            require(!samePixels(first, second) && book.chapterTitle(position) == "Дорога",
                    qPrintable("Wrong second chapter " + position));
            require(book.turnInWindow(-1) && (!separateImage || book.turnInWindow(-1))
                            && samePixels(first, book.image(book.page())),
                    "Turn back to first chapter");
            require(book.goTo(note.target)
                            && !book.searchPage("Утренний", book.page()).hits.isEmpty(),
                    "Follow note to its section");

            // While the novel's middle is outside the window, both kinds
            // of bookmark must use the same converted XHTML and word prefix.
            const auto mapped = resources->mapPosition(legacy);
            const QString following = "/FictionBook[1]/body[1]/section[3]/p[13001]/text()[1].5";
            const auto mappedNext = resources->mapPosition(following);
            while (book.refinePageEstimate()) { }
            const auto estimates = book.bookPages({ legacy, following });
            require(mapped != legacy && mappedNext != following && estimates.size() == 2
                            && estimates.first() > 0
                            && estimates == book.bookPages({ mapped, mappedNext }),
                    "Legacy FictionBook bookmarks changed estimated pages");
            require(book.wordCounts().total > 0, "Count the converted FictionBook");
            const auto oldRange = book.mainWordRange(legacy, following, {});
            const auto newRange = book.mainWordRange(mapped, mappedNext, {});
            require(newRange.count() > 0 && !(oldRange != newRange),
                    "Legacy FictionBook bookmarks changed word offsets");
            const auto nextWord = legacy.left(legacy.size() - 1) + "12";
            book.setChapters({ { "Start", legacy }, { "Next", nextWord } }, {});
            const auto counts = book.wordCounts();
            require(counts.chapters.size() == 2 && counts.chapters[0].firstWord > 0
                            && counts.chapters[1].firstWord >= counts.chapters[0].firstWord,
                    "External FictionBook entries lost their converted chapter positions");

            require(book.goTo(legacy) && book.spineItemOf(book.position()) > 10
                            && !book.searchPage("деревья", book.page()).hits.isEmpty(),
                    "Open an older paragraph position near the midpoint");
            // End just after «тихо», before the following space.
            const auto legacyEnd = legacy.left(legacy.size() - 1) + "11";
            const auto mappedEnd = resources->mapPosition(legacyEnd);
            const auto oldText = book.textRange(legacy, legacyEnd, true);
            const auto newText = book.textRange(mapped, mappedEnd, true);
            require(!oldText.text.isEmpty() && oldText.text == newText.text
                            && book.annotationRange(legacy, legacyEnd).text == newText.text
                            && oldText.context == newText.context,
                    "Read the text and context of a standalone highlight");
            const auto edited = book.annotationRange(legacy, legacy, legacyEnd, legacyEnd);
            const auto converted = book.annotationRange(mapped, mapped, mappedEnd, mappedEnd);
            const auto dragged = book.annotationRange(legacy, legacy, mappedEnd, mappedEnd);
            require(!edited.text.isEmpty() && edited.text == converted.text
                            && edited.start == converted.start && edited.end == converted.end
                            && dragged.start == converted.start && dragged.end == converted.end,
                    "Resolve both endpoints when editing a standalone highlight");
            QString oldChapter, newChapter, oldError, newError;
            require(book.comparePosition(legacyEnd, &oldError) > 0 && oldError.isEmpty(),
                    "Compare the end of a standalone highlight with its start");
            int oldPage = -1, newPage = -1;
            const int before = book.describePosition(legacy, &oldChapter, &oldPage, &oldError, {});
            const int after = book.describePosition(mapped, &newChapter, &newPage, &newError, {});
            require(oldError.isEmpty() && newError.isEmpty() && before == after
                            && oldChapter == newChapter && oldPage == newPage,
                    "Describe the same passage before and after mapping a standalone bookmark");
            require(book.pagesOf({ legacy }).value(0, -1) == book.page()
                            && !book.pageRangeRects(book.page(), { { legacy, legacyEnd } })
                                        .value(0)
                                        .isEmpty(),
                    "Show an older bookmark and highlight on the resumed page");
            require(book.intersectingRanges(resources->mapPosition(legacy),
                                            resources->mapPosition(legacyEnd),
                                            { { legacy, legacyEnd } })
                            == QVector<int>{ 0 },
                    "A new highlight overlaps the mapped legacy range");
            middle = book.image(book.page());
        }
        QFile broken(cached);
        require(broken.open(QIODevice::ReadWrite) && broken.write("!", 1) == 1,
                "Damage a converted chapter");
        broken.close();
        BookInspection repaired;
        require(provider->open(request, &repaired, nullptr) && conversions == 2
                        && provider->open(request, &repaired, nullptr) && conversions == 2,
                "Replace a damaged cache and reuse the repair");
        const auto digest = providerCacheDigest(shelf.fingerprint, repaired.providerCacheKey);
        EngineDocument eviction(test::readerFonts());
        eviction.setDocumentCache(request.cacheDirectory, digest, provider->id, bytes.size());
        require(eviction.removeDocumentCache(false) && !QFileInfo::exists(cached),
                "Evict the conversion with this book");
        if (!zipped) {
            require(provider->open(request, &repaired, nullptr) && conversions == 3,
                    "Rebuild after eviction");
            bytes.replace("Лес", "Лис");
            require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
                    "Change FictionBook content at the same path");
            file.close();
            auto current = provider->open(request, &repaired, nullptr);
            require(current && conversions == 4
                            && repaired.publication.fingerprint() != shelf.fingerprint,
                    "Do not reuse chapters from a different source");
            auto reader = current->resources(std::make_shared<SourceLease>())(
                    repaired.publication.sizes(), {}, {});
            require(eviction.removeDocumentCache(true) && !QFileInfo::exists(cached)
                            && !reader->readBounded("book.opf", ResourceCache::budgetBytes)
                                        .isEmpty(),
                    "Clearing all books preserves access through the active descriptor");
            const auto empty = QByteArray("<FictionBook><body>")
                    + QByteArray("<section><p/></section>").repeated(28000)
                    + "<section><p>Text</p></section></body></FictionBook>";
            require(file.open(QIODevice::WriteOnly) && file.write(empty) == empty.size(),
                    "Write empty sections before the first chapter");
            file.close();
            require(provider->open(request, &repaired, nullptr)
                            && provider->open(request, &repaired, nullptr) && conversions == 5,
                    "Empty sections must not overflow the cached paragraph directory");
            const auto link = directory.filePath("linked-cache");
            require(QFile::link(request.cacheDirectory, link), "Link cache directory");
            eviction.setDocumentCache(link,
                                      providerCacheDigest(repaired.publication.fingerprint(),
                                                          repaired.providerCacheKey),
                                      provider->id, empty.size());
            require(!eviction.removeDocumentCache(false) && !eviction.removeDocumentCache(true)
                            && QFileInfo::exists(cached),
                    "Cache eviction must not follow a linked directory");
        } else {
            request.chapterCache = [](const QString &, const QByteArray &, const QString &,
                                      qint64) { return QString(); };
            require(provider->open(request, &repaired, nullptr)
                            && !QFileInfo::exists(request.cacheDirectory + chapterStagingSuffix),
                    "Failed cache publication still opens and removes the staging file");
        }
    }
    setMemorySampleProvider({});
}

void markdownDocuments()
{
    using namespace kobalt;
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create a Markdown fixture folder");
    const auto cache = directory.filePath("cache");
    require(QDir().mkpath(cache), "Cannot create a Markdown cache folder");
    const BookRequest request{ directory.filePath("Letters & Notes.MARKDOWN") };
    const auto *provider = BookProviders::builtIn().resolve(request);
    require(provider && provider->id == "markdown", "Markdown provider is missing");
    auto write = [&](const QByteArray &text) {
        QFile file(request.path);
        require(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(),
                "Cannot save the Markdown fixture");
    };
    auto open = [&](EngineDocument &document, const QJsonObject &settings = {},
                    bool expected = true) {
        QString error;
        BookInspection inspection;
        auto endpoint = provider->open(request, &inspection, &error);
        require(bool(endpoint), qPrintable(error));
        auto factory = endpoint->resources(std::make_shared<SourceLease>());
        const auto &publication = inspection.publication;
        auto resources = factory(publication.sizes(), {}, {});
        document.setDocumentCache(cache, publication.fingerprint(), "markdown", inspection.size);
        OpeningResult result;
        require(document.openResources(resources, publication.sizes(), QSize(600, 800), settings,
                                       &error, {}, &result)
                        == expected,
                qPrintable(error));
        if (!expected)
            require(result.failure()
                            && result.failure()->kind == OpeningFailureKind::HostUnavailable
                            && result.failure()->reason
                                    == "error.publication_exceeds_the_memory_limit"
                            && !result.rememberRejection(),
                    "Expanded Markdown must report a retryable memory limit, including on cache hits");
    };
    // Blaze only writes a parsed-book cache for files of at least 30,000 bytes.
    write("# First\n\nAn **important** word.\n\n"
          "![Remote](https://example.org/image.jpg)\n\n<img src=\"file:///book.jpg\">\n\n"
          + QByteArray("A paragraph of ordinary *text*.\n\n").repeated(1000) + "## Second\n\nFin.");
    QString anchor;
    {
        EngineDocument parsed(test::readerFonts());
        // A kernel without MemAvailable can have less free memory than the reserve.
        setMemorySampleProvider([] {
            const QByteArray info =
                    "MemTotal: 500000 kB\nMemFree: 60000 kB\nInactive(file): 110000 kB\n";
            return MemorySample{ totalMemoryKib(info), availableMemoryKib(info), -1 };
        });
        open(parsed);
        setMemorySampleProvider({});
        const auto chapters = parsed.chapters();
        require(!parsed.openedFromCache() && parsed.pages() > 1,
                "A new Markdown document did not paginate");
        require(parsed.title() == "Letters & Notes",
                qPrintable("Wrong Markdown title: " + parsed.title()));
        require(chapters.size() == 2 && chapters.first().title == "First"
                        && chapters.last().title == "Second",
                "Markdown headings did not produce the book contents");
        while (!parsed.prepareSearch()) { }
        require(!parsed.searchText("important word", {}, 5).hits.isEmpty(),
                "Search found Markdown syntax instead of the rendered passage");
        anchor = chapters.last().position;
        Location location;
        require(parsed.locationOf(anchor, &location) && parsed.goTo(anchor) && parsed.page() > 0,
                "A Markdown heading had no usable source position");
        require(parsed.saveDocumentCache(), "Could not cache a parsed Markdown document");
    }
    const auto sharedKey = [&] {
        EngineDocument restored(test::readerFonts());
        open(restored, { { "position", anchor } });
        require(restored.openedFromCache(), "Reopening Markdown parsed the source again");
        require(restored.page() > 0, "Restoring Markdown lost its position");
        require(restored.chapters().size() == 2, "Restoring Markdown lost its headings");
        EngineDocument preview(test::readerFonts());
        QString error;
        const auto position = restored.position();
        const int pixels = restored.state().value("font_pixels").toInt();
        const appearance::Patch larger(qt::object({ { "font_pixels", pixels + 2 } }));
        require(preview.openPreview(restored, QSize(800, 600), &error, larger), qPrintable(error));
        require(preview.position() == position && preview.page() > 0
                        && preview.state().value("font_pixels").toInt() == pixels + 2
                        && restored.state().value("font_pixels").toInt() == pixels,
                "A Markdown preview lost its passage or changed the source font");
        const DocumentCacheProbe current(restored, markdownCacheFormat);
        DocumentCacheScope scope(cache);
        require(scope.enabled() && ldomDocCache::koblazeIndexed(current.name, current.checksum, 0),
                "New Markdown documents must use the current format");
        return DocumentCacheProbe(restored, 27);
    }();
    sharedKey.rekey(cache);
    const auto oldKey = [&] {
        EngineDocument legacy(test::readerFonts());
        open(legacy, { { "position", anchor } });
        require(!legacy.openedFromCache() && legacy.page() > 0 && legacy.chapters().size() == 2,
                "Markdown must reject format 27 and restore the saved passage and headings");
        return DocumentCacheProbe(legacy, 26);
    }();
    oldKey.rekey(cache);
    {
        EngineDocument incompatible(test::readerFonts());
        open(incompatible, { { "position", anchor } });
        require(!incompatible.openedFromCache() && incompatible.page() > 0,
                "Markdown must reject format 26 and keep the saved passage");
    }
    // The source fits 40 KiB but escaping ampersands expands the HTML beyond it.
    write(QByteArray("A & B.\n\n").repeated(4000));
    const auto constrained = [] { return MemorySample{ 500000, 100280 }; };
    for (int pass = 0; pass < 3; ++pass) {
        EngineDocument book(test::readerFonts());
        if (pass != 1)
            setMemorySampleProvider(constrained);
        open(book, {}, pass == 1);
        setMemorySampleProvider({});
        if (pass == 1)
            require(book.saveDocumentCache(), "Cache Markdown with expanded HTML");
    }
    write(QByteArray(10 * 1024 * 1024, ' ') + "\n# Large note\n");
    {
        EngineDocument large(test::readerFonts());
        open(large);
        require(large.chapters().size() == 1, "Blaze truncated large Markdown");
    }
    write("# Hi");
    EngineDocument shortNote(test::readerFonts());
    open(shortNote);
    require(!shortNote.openedFromCache() && shortNote.chapters().size() == 1
                    && shortNote.chapters().first().title == "Hi",
            "A short note fell back to plain text or stale cache data");
}

void nameTableCacheRestoresAndCopiesEntries()
{
    LDOMNameIdMap names(2);
    names.AddItem(1, lString32(U"discard-one"), nullptr);
    names.AddItem(2, lString32(U"discard-two"), nullptr);
    names.Clear();
    names.AddItem(300, lString32(U"retained"), nullptr);

    LDOMNameIdMap copied(names);
    const auto *entry = copied.findItem(U"retained");
    require(entry && entry->id == 300 && entry == copied.findItem(lUInt16(300)),
            "The copied name indexes must share the same live entry");
    require(!copied.findItem(U"discard-two") && entry != names.findItem(U"retained"),
            "A name-table copy must be independent and omit discarded entries");

    for (lUInt16 index = 1; index <= 3; ++index) {
        lString32 symbol(U"additional-");
        symbol.appendDecimal(index);
        copied.AddItem(index, symbol, nullptr);
    }
    SerialBuf bytes(0, true);
    copied.serialize(bytes);
    bytes.setPos(0);
    LDOMNameIdMap restored(1);
    require(restored.deserialize(bytes) && restored.idByName("retained") == 300
                    && restored.idByName("additional-3") == 3,
            "A cached name table must restore entries past the initial capacity");

    names.AddItem(65521, lString32(U"large-id"), nullptr);
    require(names.idByName("large-id") == 65521,
            "Growing the live table must not wrap its capacity at a large name ID");
}

void sharedChapterBudget()
{
    QTemporaryDir directory;
    const auto path = Utf8ToUnicode(directory.path().toUtf8().constData());
    QFile interrupted(directory.path() + kobalt::chapterStagingSuffix);
    require(interrupted.open(QIODevice::WriteOnly), "Stage interrupted conversion");
    interrupted.close();
    {
        kobalt::DocumentCacheScope scope(directory.path());
        require(scope.enabled() && !interrupted.exists(), "Clean interrupted conversion");
    }
    const auto add = [&](const char *name) {
        QFile source(directory.filePath("temporary"));
        require(source.open(QIODevice::WriteOnly) && source.resize(400), "Stage chapters");
        source.close();
        return ldomDocCache::koblazeChapters(
                Utf8ToUnicode(name), Utf8ToUnicode(source.fileName().toUtf8().constData()), 400);
    };
    lString32 dom;
    require(directory.isValid() && ldomDocCache::init(path, 900) && !add("fiction").empty()
                    && ldomDocCache::createNew(U"epub", 1, 0, 400, dom).get(),
            "Share the index with a parsed EPUB");
    ldomDocCache::close();
    require(ldomDocCache::init(path, 900)
                    && !ldomDocCache::koblazeChapters(U"fiction", lString32(), 0).empty()
                    && !add("other").empty() && !ldomDocCache::koblazeIndexed(U"epub", 1, 0),
            "Touching a conversion makes the EPUB least recently used");
    require(ldomDocCache::createNew(U"fiction", 2, 0, 400, dom).get(),
            "Write a rendered layout alongside a conversion");
    require(ldomDocCache::removeObsolete(U"fiction", dom)
                    && !ldomDocCache::koblazeChapters(U"fiction", lString32(), 0).empty(),
            "Replacing the parsed layout keeps converted chapters");
    ldomDocCache::close();
    require(ldomDocCache::init(path, 900)
                    && ldomDocCache::koblazeChapters(U"other", lString32(), 0).empty()
                    && ldomDocCache::koblazeRemove(U"fiction")
                    && QDir(directory.path()).entryList({ "*.cr3" }, QDir::Files).isEmpty(),
            "Evict an older conversion, then clear both entries for one book");
    ldomDocCache::close();
}

void directoryIndexReplacement()
{
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create a document cache directory");
    const auto path = Utf8ToUnicode(directory.path().toUtf8().constData());
    const auto open = [&] { return ldomDocCache::init(path, 1024 * 1024); };
    const auto index = directory.filePath("cr3cache.inx");
    const auto temporary = index + ".tmp";
    lString32 file;
    require(open() && ldomDocCache::createNew(U"alpha", 1, 0, 10, file).get()
                    && ldomDocCache::createNew(U"beta", 2, 0, 10, file).get(),
            "Cannot populate the document index");
    ldomDocCache::close();
    const auto contents = [&] {
        QFile input(index);
        require(input.open(QIODevice::ReadOnly), "Missing document index");
        return input.readAll();
    };
    const auto original = contents();
    // An interrupted save leaves a partial sibling. Block the next write
    // as well, then retry the same reorder without reopening the cache.
    QFile interrupted(temporary);
    require(interrupted.open(QIODevice::WriteOnly) && interrupted.write("partial") == 7,
            "Cannot simulate an interrupted index write");
    interrupted.close();
    require(open() && ldomDocCache::koblazeIndexed(U"alpha", 1, 0)
                    && ldomDocCache::koblazeIndexed(U"beta", 2, 0),
            "An interrupted index replacement lost a book");
    require(QFile::remove(temporary) && QDir().mkdir(temporary),
            "Cannot block the temporary index");
    require(ldomDocCache::openExisting(U"alpha", 1, 0, file).get() && contents() == original,
            "A failed replacement changed the live index");
    require(QDir().rmdir(temporary) && ldomDocCache::openExisting(U"alpha", 1, 0, file).get()
                    && contents() != original && !QFile::exists(temporary),
            "A failed replacement prevented retry");
    ldomDocCache::close();
    require(open() && ldomDocCache::koblazeIndexed(U"alpha", 1, 0)
                    && ldomDocCache::koblazeIndexed(U"beta", 2, 0),
            "Reopening the replaced index lost a book");
    ldomDocCache::close();
    require(QFile::remove(index) && QDir().mkdir(index) && !open() && !QFile::exists(temporary),
            "A failed rename left a temporary index or reported success");
}

class ShortRead : public StreamProxy
{
public:
    using StreamProxy::StreamProxy;
    bool fail = true;

    lvopen_mode_t GetMode() override { return _base->GetMode(); }

    lverror_t Read(void *data, lvsize_t size, lvsize_t *read) override
    {
        if (fail && GetPos() == 0) {
            fail = false;
            *read = 0;
            return LVERR_OK;
        }
        return StreamProxy::Read(data, size, read);
    }
};

void bufferedReadRetries()
{
    char source[] = "retry";
    LVStreamRef base(new ShortRead(LVCreateMemoryStream(source, sizeof(source))));
    auto stream = LVCreateBufferedStream(base, 4096);
    char result[sizeof(source)] = {};
    lvsize_t count = 1;
    require(stream->Read(result, sizeof(result), &count) == LVERR_FAIL && count == 0
                    && stream->GetPos() == 0,
            "A short buffered read consumed data");
    require(stream->Read(result, sizeof(result), &count) == LVERR_OK && count == sizeof(source)
                    && std::memcmp(result, source, count) == 0,
            "A retry reused the incomplete block");
}

class BufferedWriteFault : public StreamProxy
{
public:
    enum class Fault { none, write, shortWrite, sync };
    Fault fault = Fault::none;

    explicit BufferedWriteFault(int size = 16)
        : StreamProxy(LVCreateMemoryStream(nullptr, 0, false, LVOM_READWRITE))
    {
        const char empty[16] = {};
        lvsize_t count = 0;
        require(_base->Write(empty, size, &count) == LVERR_OK && count == lvsize_t(size)
                        && _base->SetPos(0) == 0,
                "Cannot create the buffered cache fault fixture");
    }

    lvopen_mode_t GetMode() override { return _base->GetMode(); }

    lverror_t Write(const void *buffer, lvsize_t count, lvsize_t *written) override
    {
        if (fault == Fault::shortWrite) {
            fault = Fault::none;
            return StreamProxy::Write(buffer, count - 1, written);
        }
        if (fault == Fault::write) {
            fault = Fault::none;
            *written = 0;
            return LVERR_FAIL;
        }
        return StreamProxy::Write(buffer, count, written);
    }

    lverror_t Flush(bool) override
    {
        if (fault == Fault::sync) {
            fault = Fault::none;
            return LVERR_FAIL;
        }
        return LVERR_OK;
    }
};

void bufferedCacheWriteRetries()
{
    using Fault = BufferedWriteFault::Fault;
    for (const auto mode : { Fault::write, Fault::shortWrite, Fault::sync }) {
        auto *fault = new BufferedWriteFault();
        const LVStreamRef base(fault);
        const auto stream = LVCreateBlockWriteStream(base, 4, 3);
        require(stream.get() != base.get(), "The fault test needs the buffered write stream");
        const char data[] = "abcdefgh";
        lvsize_t done = 0;
        require(stream->Write(data, 8, &done) == LVERR_OK && done == 8,
                "Cannot fill the block write cache");
        fault->fault = mode;
        CRTimerUtil expired(0);
        require((mode == Fault::sync ? stream->Flush(true) : stream->Flush(false, expired))
                        == LVERR_FAIL,
                "Buffered stream reported success after a failed write or flush");
        require(stream->Flush(true) == LVERR_OK && base->SetPos(0) == 0,
                "Cannot retry the buffered write or flush");
        char result[8];
        require(base->Read(result, sizeof(result), &done) == LVERR_OK && done == sizeof(result)
                        && std::memcmp(result, data, sizeof(result)) == 0,
                "Buffered stream lost bytes when a write failed");
    }

    auto *fault = new BufferedWriteFault();
    const LVStreamRef base(fault);
    const auto stream = LVCreateBlockWriteStream(base, 4, 2);
    const char data[] = "abcdefghijkl";
    lvsize_t done = 0;
    require(stream->Write(data, 8, &done) == LVERR_OK && done == 8,
            "Cannot fill buffers for the eviction check");
    fault->fault = Fault::write;
    require(stream->Write(data + 8, 4, &done) == LVERR_FAIL && done == 0,
            "Buffered stream reported success after a failed eviction");
    require(stream->Write(data + 8, 4, &done) == LVERR_OK && done == 4
                    && stream->Flush(true) == LVERR_OK && base->SetPos(0) == 0,
            "Cannot retry the evicted write");
    char result[12];
    require(base->Read(result, sizeof(result), &done) == LVERR_OK && done == sizeof(result)
                    && std::memcmp(result, data, sizeof(result)) == 0,
            "Failed eviction lost an altered block");

    const LVStreamRef shortFile(new BufferedWriteFault(4));
    const auto growing = LVCreateBlockWriteStream(shortFile, 8, 2);
    const char zero = 0;
    require(growing->Write(data, 1, &done) == LVERR_OK && done == 1 && growing->SetPos(4) == 4
                    && growing->Write(&zero, 1, &done) == LVERR_OK && done == 1
                    && growing->Flush(true) == LVERR_OK && shortFile->GetSize() == 5
                    && shortFile->SetPos(4) == 4,
            "Appending a zero byte to a buffered block did not extend the file");
    char last = 1;
    require(shortFile->Read(&last, 1, &done) == LVERR_OK && done == 1 && last == 0,
            "The appended byte did not survive the buffered stream flush");
}
} // namespace

// Work between two build steps must not replace or close the parked cache.
static void parkedCache()
{
    QTemporaryDir root;
    require(root.isValid(), "Cannot create the parked cache fixture");
    kobalt::DocumentCacheScope owner(root.path() + "/owner");
    require(owner.enabled(), "Cannot open the build cache");
    ldomDocCache::koblazeSuspend(true);
    {
        kobalt::DocumentCacheScope other(root.path() + "/other");
        require(!other.enabled(), "Another document replaced the parked cache");
        require(!ldomDocCache::close() && !ldomDocCache::clear(),
                "Another document changed the parked cache");
    }
    ldomDocCache::koblazeSuspend(false);
    require(ldomDocCache::enabled(), "The parked cache was closed");
    lString32 path;
    auto stream = ldomDocCache::createNew(U"parked-book", 1, 0, 1024 * 1024, path);
    require(!stream.isNull()
                    && QString::fromUtf8(UnicodeToUtf8(path).c_str())
                               .startsWith(root.path() + "/owner/"),
            "The resumed build writes to another document's cache");
    require(path.endsWith(U"/parked-book.00000001.0.cr3"), "The cache filename format changed");
}

// Observe the actual node stage of the finite adapter save without sleeping
// or depending on how much a host can write before its timer expires.
class NodeSaveTrace : public CRLog
{
public:
    explicit NodeSaveTrace(std::function<void()> onFirstBlock)
        : onFirstBlock_(std::move(onFirstBlock)), previous_(CRLOG)
    {
        curr_level = LL_TRACE;
        CRLOG = this;
    }

    ~NodeSaveTrace() override { CRLOG = previous_; }

    int nodeSteps = 0;

private:
    void log(const char *, const char *message, va_list) override
    {
        if (std::strcmp(message, "ldomDocument::saveChanges() - node data") == 0
            && ++nodeSteps == 1)
            onFirstBlock_();
    }

    std::function<void()> onFirstBlock_;
    CRLog *previous_;
};

static void nodeSaveYields()
{
    QTemporaryDir root;
    require(root.isValid(), "Cannot create the node save fixture");
    // Each song contributes several element and text nodes. The fixture
    // spans multiple 4096-node blocks of both kinds.
    require(kobalt::test::writeBook(root.path(), "nodes.epub", kobalt::test::songbook(2000)),
            "Cannot create the multi-block EPUB");
    QFile epub(root.filePath("nodes.epub"));
    require(epub.open(QIODevice::ReadOnly), "Cannot read the multi-block EPUB");
    const auto bytes = epub.readAll();
    const auto cache = root.filePath("cache");
    const auto open = [&](kobalt::EngineDocument &document) {
        QString error;
        document.setDocumentCache(cache, QByteArray(64, 'b'), "node-save-test", bytes.size());
        require(document.open(bytes, QSize(1072, 1328), {}, &error), qPrintable(error));
    };

    QImage savedPage;
    int pages = 0;
    {
        kobalt::EngineDocument document(kobalt::test::readerFonts());
        open(document);
        pages = document.pages();
        require(!document.openedFromCache() && pages > 1, "Expected a cold multi-page document");
        bool finished = false;
        bool turned = false;
        QObject foreground;
        NodeSaveTrace trace([&] {
            require(kobalt::qt::invoke(
                            &foreground,
                            [&] {
                                require(!finished, "The node save passed the queued page turn");
                                turned = document.go(pages - 1);
                            },
                            Qt::QueuedConnection),
                    "Cannot queue a foreground page turn");
        });
        for (int step = 0; !finished && step < 100; ++step) {
            // A generous finite budget isolates the guaranteed node-block
            // yield from timeouts in the other save stages.
            finished = document.saveDocumentCacheStep(10000);
            QCoreApplication::sendPostedEvents(&foreground, QEvent::MetaCall);
        }
        require(finished && turned && trace.nodeSteps >= 4,
                "The finite save did not resume across multiple node blocks");
        require(document.page() == pages - 1, "The queued turn did not move to the last page");
        savedPage = document.image(pages - 1);
    }

    kobalt::EngineDocument restored(kobalt::test::readerFonts());
    open(restored);
    require(restored.openedFromCache() && restored.pages() == pages,
            "The resumed node save did not reopen from the cache");
    require(restored.go(pages - 1) && samePixels(restored.image(pages - 1), savedPage),
            "The resumed cache changed the final page");
}

// Kobo extracts wrapped system fonts to a private directory on each start.
static void temporaryFontCopies(const QByteArray &book)
{
    using namespace kobalt;
    const auto original = test::readerFonts();
    require(!original.sources.bundled.isEmpty(), "Missing a reading font");
    const auto path = original.sources.bundled.first();
    const auto name = QDir(test::readerAssets().file("fonts")).relativeFilePath(path);
    QFile font(path);
    require(font.open(QIODevice::ReadOnly), "Cannot read font for the cache test");
    const auto bytes = font.readAll();
    QTemporaryDir cache;
    require(cache.isValid(), "Cannot create font cache test directory");
    const auto open = [&](FontCopies &copies, const QByteArray &content, bool cold) {
        auto inputs = original;
        inputs.sources.bundled[0] = copies.file(name, content);
        require(!inputs.sources.bundled.first().isEmpty(), "Cannot copy the reading font");
        inputs.contentAddressedFontDirectory = copies.directory();
        EngineDocument model(inputs);
        model.setDocumentCache(cache.path(), QByteArray(64, 'a'), "copy-font-test", 1024 * 1024);
        QString error;
        require(model.open(book, { 1072, 1328 }, {}, &error), qPrintable(error));
        require(model.openedFromCache() != cold && model.saveDocumentCache(),
                "Unexpected document cache state with copied fonts");
        return fontMan->GetFontListHash(-1);
    };
    FontCopies first, second;
    require(first.directory() != second.directory(), "Test needs two different font directories");
    const auto firstHash = open(first, bytes, true);
    const auto files = QDir(cache.path()).entryList({ "*.cr3" }, QDir::Files);
    require(files.size() == 1, "Cannot find the font cache test document");
    const auto cacheFile = cache.filePath(files.first());
    QFile saved(cacheFile);
    const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
    require(saved.open(QIODevice::ReadWrite)
                    && saved.setFileTime(oldTime, QFileDevice::FileModificationTime),
            "Cannot set the cached layout timestamp");
    saved.close();
    require(open(second, bytes, false) == firstHash
                    && QFileInfo(cacheFile).lastModified() == oldTime,
            "Identical font bytes in another temporary directory invalidated the layout");
    require(open(second, bytes + 'x', false) != firstHash,
            "Replacing the bytes kept the same font list hash");
    require(QFileInfo(cacheFile).lastModified() != oldTime,
            "Replacing the font did not rewrite the document cache");
}

// Run the writer with the previous engine and the checker with its replacement.
// The checker requires a real cache hit, then compares it with a fresh parse.
static void checkCompatibility(const QByteArray &bytes, const QString &root, bool write)
{
    QString variableFamily;
    for (const auto &font : kobalt::discoverReadingFonts(kobalt::test::readerFonts().sources))
        if (font.opticalSizeAxis.available()) {
            variableFamily = font.family;
            break;
        }
    require(!variableFamily.isEmpty(), "Missing compatibility variable-font fixture");
    const auto fingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    const QByteArray policy(KOBALT_LAYOUT_POLICY);
    for (int scene = 0; scene < 5; ++scene) {
        const auto directory = root + "/" + QString::number(scene) + "/.cache";
        require(QDir().mkpath(QFileInfo(directory).absolutePath()),
                "Cannot create compatibility cache root");
        const QSize viewport(1072, 1328);
        auto settings = kobalt::qt::object(
                { { "text_alignment", "left" }, { "bold_reading", scene == 1 ? "bold" : "off" } });
        if (scene == 2 || scene == 3) {
            settings["font_face"] = variableFamily;
            settings["font_optical_size"] = scene == 2 ? 12 : 36;
        }
        const QByteArray css =
                scene == 4 ? QByteArray("body{writing-mode:vertical-rl}") : QByteArray();
        QString error;
        const auto prepare = [&](kobalt::EngineDocument &document, bool cached) {
            document.setUserStyleSheet(css);
            if (cached)
                document.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
            require(document.open(bytes, viewport, settings, &error), qPrintable(error));
        };
        if (write) {
            kobalt::EngineDocument document(kobalt::test::readerFonts());
            prepare(document, true);
            require(!document.openedFromCache(), "Compatibility writer requires an empty cache");
            require(document.saveDocumentCache(), "Cannot write compatibility cache");
        } else {
            const auto before = QDir(directory).entryList({ "*.cr3" }, QDir::Files);
            require(before.size() == 1, "Missing previous-engine compatibility cache");
            {
                kobalt::EngineDocument cached(kobalt::test::readerFonts()),
                        fresh(kobalt::test::readerFonts());
                prepare(cached, true);
                require(cached.openedFromCache(),
                        "The upgraded engine discarded the previous cache");
                if (!cached.resourceStats()["model_layout_reused"].toBool())
                    std::printf("Compatibility scene %d reused the parsed book and repaginated\n",
                                scene);
                prepare(fresh, false);
                require(cached.pages() == fresh.pages() && cached.title() == fresh.title(),
                        "Previous-engine cache changed page count or title");
                for (int page = 0; page < fresh.pages(); ++page) {
                    require(fresh.go(page) && cached.go(page), "Cannot select compatibility page");
                    const auto freshImage = fresh.image(page), cachedImage = cached.image(page);
                    require(samePixels(freshImage, cachedImage),
                            "Previous-engine cached page differs from a fresh upgraded parse");
                }
                const int middle = fresh.pages() / 2;
                require(cached.goTo(fresh.pageStart(middle)) && cached.page() == middle,
                        "Previous-engine cache changed a reading anchor");
                const auto a = cached.chapters(), b = fresh.chapters();
                require(a.size() == b.size(), "Previous-engine cache lost chapters");
                for (int i = 0; i < a.size(); ++i)
                    require(a[i].title == b[i].title && a[i].page == b[i].page
                                    && a[i].position == b[i].position,
                            "Previous-engine cache changed a chapter anchor");
                require(cached.saveDocumentCache(), "Cannot save the upgraded cached layout");
            }
            require(QDir(directory).entryList({ "*.cr3" }, QDir::Files) == before,
                    "A compatible update replaced the parsed-book cache identity");
            const auto path = directory + "/" + before.first();
            const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
            QFile file(path);
            require(file.open(QIODevice::ReadWrite)
                            && file.setFileTime(oldTime, QFileDevice::FileModificationTime),
                    "Cannot set compatibility cache timestamp");
            file.close();
            kobalt::EngineDocument reopened(kobalt::test::readerFonts());
            prepare(reopened, true);
            require(reopened.openedFromCache()
                            && reopened.resourceStats()["model_layout_reused"].toBool()
                            && reopened.saveDocumentCache(),
                    "Cannot reopen the upgraded cache");
            require(QFileInfo(path).lastModified() == oldTime,
                    "The upgraded cache rebuilt its layout on every reopening");
        }
    }
    puts(write ? "PASS: previous-engine caches written"
               : "PASS: previous-engine cache reuse, pixels, anchors and stable reopening");
}

// The contents root records in its percentage field which pagination made its
// page numbers. A new root must start without calculated page numbers.
static void newContentsRootHasNoPageNumbers()
{
    alignas(LVTocItem) unsigned char storage[sizeof(LVTocItem)];
    std::memset(storage, 0xA5, sizeof(storage));
    auto *root = new (storage) LVTocItem(nullptr);
    const int initial = root->getPercent();
    root->~LVTocItem();
    require(initial == 0, "A new contents root must start with no calculated page numbers");
}

static void terminalStyleInvalidatesLayout()
{
    struct Document : ldomDocument
    {
        lUInt32 fingerprint() { return calcStyleHash(false); }

        lUInt32 cachedNodeHash() const { return _nodeStyleHash; }

        bool hasStoredStyle(ldomNode *node) { return getNodeStyleIndex(node->getDataIndex()) != 0; }

        bool hasStoredFont(ldomNode *node) { return getNodeFontIndex(node->getDataIndex()) != 0; }

        using tinyNodeCollection::calcFinalBlocks;
        using tinyNodeCollection::dropStyles;
        using tinyNodeCollection::updateLoadedStyles;
    };

    require(InitFontManager(lString8()), "Cannot initialize fonts for the render fingerprint");
    require(fontMan->RegisterFont(lString8(KOBALT_FONT_DIRECTORY "/IBMPlexSans-Regular.ttf")),
            "Cannot register the render fingerprint fixture font");
    auto font = fontMan->GetFont(18, 400, false, css_ff_sans_serif, lString8("IBM Plex Sans"));
    require(!font.isNull(), "Cannot load the render fingerprint fixture font");
    {
        Document doc;
        auto *root = doc.getRootNode();
        css_style_ref_t block(new css_style_rec_t());
        block->display = css_d_block;
        block->font_name = lString8("IBM Plex Sans");
        block->font_family = css_ff_sans_serif;
        block->font_size = css_length_t(css_val_px, 18 * 256);
        auto *terminal = root;
        while ((terminal->getDataIndex() >> 4) < TNC_PART_LEN) {
            terminal->setStyle(block);
            terminal->setFont(font);
            terminal = root->insertChildElement(el_p);
        }
        require(terminal->isElement() && (terminal->getDataIndex() >> 4) == TNC_PART_LEN,
                "The final element must occupy the first slot in a new part");
        require(!doc.validateDocument(),
                "Validation must reject the terminal node without a style or font");
        terminal->setRendMethod(erm_final);
        require(doc.calcFinalBlocks() == 1, "The terminal final block must be counted");

        terminal->setStyle(block);
        require(!doc.hasStoredFont(terminal) && doc.updateLoadedStyles(true)
                        && doc.hasStoredFont(terminal),
                "Loaded styles must restore the terminal node font");
        require(doc.validateDocument(),
                "Validation must accept the restored terminal style and font");
        const auto initial = doc.fingerprint();
        require(doc.cachedNodeHash() != 0, "The initial node hash must be cached");
        doc.updateRenderContext();
        require(doc.checkRenderContext(), "The unchanged render context must be reusable");

        css_style_ref_t inlineStyle(new css_style_rec_t());
        inlineStyle->display = css_d_inline;
        terminal->setStyle(inlineStyle);
        require(doc.cachedNodeHash() == 0, "Changing the style must invalidate the node hash");
        require(doc.fingerprint() != initial && !doc.checkRenderContext(),
                "Changing the final element at a part boundary must invalidate the render context");
        doc.dropStyles();
        require(!doc.hasStoredStyle(terminal) && !doc.hasStoredFont(terminal),
                "Dropping styles must clear the terminal node's cached indices");
    }
    font.Clear();
    ShutdownFontManager();
}

// A whole-book build that opened the parsed book from the cache and is given up leaves that
// cache valid. One that parsed the book and is given up leaves no cache that looks valid.
enum class HybridSave { InterruptedBuild, BeforeTurn, AcrossTurn, CloseBeforeAdoption };

static void wholeBookBuild(const QByteArray &bytes, HybridSave save)
{
    QTemporaryDir cacheRoot;
    require(cacheRoot.isValid(), "Cannot create a document cache directory");
    const kobalt::storage::Paths paths{ cacheRoot.path() };
    const auto cacheDirectory = paths.documentCache();
    bool ready = false;
    kobalt::storage::runOnWriterThread(
            [&] { ready = kobalt::storage::prepareDocumentCache(paths, [] { return false; }); });
    require(ready, "Cannot prepare the Kobo document cache");
    const QByteArray fingerprint(64, 'a'), policy("stopped-build-test");
    const QString identity = QStringLiteral("file:///hybrid.epub");
    const auto annotations = [&](kobalt::EngineDocument &reader, bool saveMarks) {
        kobalt::BookmarkStore bookmarks(paths.annotations(), identity, fingerprint, "Hybrid",
                                        paths.database());
        kobalt::HighlightStore highlights(paths.annotations(), identity, fingerprint, "Hybrid",
                                          paths.database());
        require(bookmarks.load() && highlights.load(), "Cannot load Hybrid annotations");
        if (saveMarks) {
            const auto created = QDateTime::currentDateTimeUtc();
            const auto word = reader.annotationPageEdges().first;
            require(!word.text.isEmpty(), "The chapter needs a word to highlight");
            bookmarks.setBookmarks({ { reader.pageStart(reader.page()), "Title",
                                       reader.pageExcerpt(reader.page()), created } });
            highlights.setHighlights(
                    { { "passage", word.start, word.end, word.text, "Title", created } });
            require(bookmarks.save() && highlights.save(), "Cannot save Hybrid annotations");
            return;
        }
        require(bookmarks.bookmarks().size() == 1 && highlights.highlights().size() == 1,
                "A stepped save lost a bookmark or highlight");
        const auto &mark = bookmarks.bookmarks().first();
        const auto &hit = highlights.highlights().first();
        const int page = reader.pagesOf({ mark.position }).value(0, -1);
        require(page >= 0 && reader.pageExcerpt(page) == mark.excerpt
                        && reader.textRange(hit.start, hit.end).text == hit.text
                        && !reader.pageRangeRects(page, { { hit.start, hit.end } })
                                    .value(0)
                                    .isEmpty(),
                "A reopened bookmark or highlight changed passage");
    };
    const QSize size(1072, 1328);
    QString passage;
    QImage displayed;
    int exactPages = 0;
    QString error;
    const auto cacheFiles = [&] {
        return QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
    };
    // The dirty flag of the cache file header, or -1 without a file.
    const auto dirty = [&](const QString &name) {
        QFile file(cacheDirectory + "/" + name);
        if (!file.open(QIODevice::ReadOnly))
            return -1;
        const auto header = file.read(48);
        if (header.size() < 44)
            return -1;
        quint32 flag = 0;
        memcpy(&flag, header.constData() + 40, 4);
        return int(flag);
    };
    // Opens spine item 1 as a chapter and gives its whole-book build up at its stop check
    // `stopAt`. Zero lets the build complete.
    const auto build = [&](int stopAt) {
        kobalt::EngineDocument chapter(kobalt::test::readerFonts());
        chapter.setDocumentCache(cacheDirectory, fingerprint, policy, 1024 * 1024);
        chapter.setChapterSlices(25);
        const QJsonObject window{ { "koblaze_first_spine_item", 1 },
                                  { "koblaze_last_spine_item", 1 } };
        require(chapter.open(bytes, size, window, &error), qPrintable(error));
        require(chapter.bookFraction() >= 0, "The book did not open as a chapter");
        int calls = 0;
        const auto result =
                chapter.prepareFullDocument([&] { return stopAt <= 0 || ++calls < stopAt; });
        require((result == kobalt::Engine::FullDocument::Ready) == (stopAt <= 0),
                "The whole-book build did not stop where the test stopped it");
        if (save != HybridSave::InterruptedBuild) {
            if (save == HybridSave::AcrossTurn || save == HybridSave::CloseBeforeAdoption) {
                annotations(chapter, true);
                require(!chapter.saveDocumentCacheStep(1), "The save must have another step");
                if (save == HybridSave::CloseBeforeAdoption) {
                    passage = chapter.position();
                    displayed = chapter.image(chapter.page());
                    return;
                }
                const auto position = chapter.position();
                require(chapter.setChapterMode(false, {}, {}) && chapter.position() == position,
                        "A pending cache write moved the passage during adoption");
                require(chapter.turnInWindow(1), "Cannot turn during a cache save");
                chapter.releaseRetired();
                passage = chapter.position();
                displayed = chapter.image(chapter.page());
                exactPages = chapter.pages();
            }
            const auto shown = chapter.position();
            const auto image = chapter.image(chapter.page());
            bool done = false;
            for (int step = 0; !done && step < 100; ++step)
                done = chapter.saveDocumentCacheStep(20);
            const auto files = cacheFiles();
            require(done && files.size() == 1 && dirty(files.first()) == 0,
                    "The completed Hybrid layout left an unfinished cache");
            require(chapter.position() == shown && chapter.image(chapter.page()) == image,
                    "Saving a Hybrid layout changed the displayed page");
            if (save == HybridSave::BeforeTurn)
                require(chapter.bookFraction() >= 0 && chapter.fullDocumentReady(),
                        "Saving the completed layout replaced the visible chapter");
            return;
        }
        if (result == kobalt::Engine::FullDocument::Ready)
            require(chapter.setChapterMode(false, kobalt::appearance::Patch(QJsonObject()), QSize(),
                                           {}, {}),
                    "Cannot adopt the whole book");
    };
    const auto opensFromCache = [&] {
        kobalt::EngineDocument again(kobalt::test::readerFonts());
        again.setDocumentCache(cacheDirectory, fingerprint, policy, 1024 * 1024);
        require(again.open(bytes, size, {}, &error), qPrintable(error));
        if (!passage.isEmpty())
            require(again.goTo(passage) && again.position() == passage
                            && (!exactPages || again.pages() == exactPages)
                            && samePixels(again.image(again.page()), displayed),
                    "Reopening after a stepped save changed the reading passage or pagination");
        if (!passage.isEmpty())
            annotations(again, false);
        return again.openedFromCache();
    };

    if (save != HybridSave::InterruptedBuild) {
        build(0);
        if (save == HybridSave::CloseBeforeAdoption) {
            const auto files = cacheFiles();
            const bool complete = files.size() == 1 && dirty(files.first()) == 0;
            require(opensFromCache() == complete,
                    "Closing before adoption left an unusable or incomplete cache marked valid");
        } else
            require(opensFromCache(), "The completed Hybrid save did not reopen");
        return;
    }

    // Without a cache, a build that is given up while it parses leaves no valid cache.
    build(5);
    for (const auto &name : cacheFiles())
        require(dirty(name) != 0, "A stopped build of a parsed book left a clean cache file");
    require(!opensFromCache(), "A stopped build of a parsed book left a cache that opens");

    {
        kobalt::EngineDocument parsed(kobalt::test::readerFonts());
        parsed.setDocumentCache(cacheDirectory, fingerprint, policy, 1024 * 1024);
        require(parsed.open(bytes, size, {}, &error), qPrintable(error));
        require(parsed.saveDocumentCache(), "Cannot save the parsed book");
    }
    const auto files = cacheFiles();
    require(files.size() == 1 && dirty(files.first()) == 0, "No clean document cache was written");
    // One: before the cache is loaded. The others: after it, at different stages of the layout.
    // Zero: a build that completes.
    for (const int stopAt : { 1, 2, 5, 20, 0 }) {
        build(stopAt);
        require(dirty(files.first()) == 0, "A whole-book build marked a valid cache dirty");
        require(opensFromCache(), "A whole-book build left a cache that does not open");
    }
}

// Checks parsed and cached pixel equality, chapters, typography changes, Bionic modes, fingerprints and cache policies.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const bool compatibility = argc == 4
            && (QByteArray(argv[1]) == "--write-compatibility"
                || QByteArray(argv[1]) == "--check-compatibility");
    require(argc == 2 || compatibility,
            "Pass the document-cache EPUB fixture or compatibility mode");
    QFile file(QString::fromLocal8Bit(argv[compatibility ? 2 : 1]));
    require(file.open(QIODevice::ReadOnly), "Cannot read document-cache fixture");
    const auto bytes = file.readAll();
    if (compatibility) {
        checkCompatibility(bytes, QString::fromLocal8Bit(argv[3]),
                           QByteArray(argv[1]) == "--write-compatibility");
        return 0;
    }
    QString error;
    nameTableCacheRestoresAndCopiesEntries();
    terminalStyleInvalidatesLayout();
    newContentsRootHasNoPageNumbers();
    bufferedCacheWriteRetries();
    bufferedReadRetries();
    directoryIndexReplacement();
    sharedChapterBudget();
    if (const char *cacheError = ldomDocCache::koblazeCacheWriteFailureChecks())
        require(false, cacheError);
    temporaryFontCopies(bytes);
    parkedCache();
    nodeSaveYields();
    wholeBookBuild(bytes, HybridSave::InterruptedBuild);
    wholeBookBuild(bytes, HybridSave::BeforeTurn);
    wholeBookBuild(bytes, HybridSave::AcrossTurn);
    wholeBookBuild(bytes, HybridSave::CloseBeforeAdoption);
    standaloneTextLayout();
    standaloneBooks();
    fictionContinuations();
    fictionWindows();
    markdownDocuments();
    {
        // A book saved to the document cache opens without parsing. It must
        // match a parsed book, including Kobalt's prose markers, and a changed
        // fingerprint or policy must parse again.
        QTemporaryDir cacheRoot;
        require(cacheRoot.isValid(), "Cannot create a document cache directory");
        const kobalt::storage::Paths paths{ cacheRoot.path() };
        const auto cacheDirectory = paths.documentCache();
        const auto prepare = [&] {
            bool ready = false;
            kobalt::storage::runOnWriterThread([&] {
                ready = kobalt::storage::prepareDocumentCache(paths, [] { return false; });
            });
            require(ready, "Cannot prepare the Kobo document cache");
        };
        prepare();
        const QByteArray fingerprint(64, 'a'), policy("document-cache-test");
        const auto epubChecksum = kobalt::documentCacheChecksum(policy, 1, kobalt::epubCacheFormat);
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 16),
                "A cache created before landmark and printed-page parsing still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 17),
                "A cache created before the raw style and script parsing fix still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 18),
                "A cache created before object-fit was stored still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 19),
                "A cache created before the custom spacing markers still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 20),
                "A cache created before UTF-16 surrogate pairs and both corner radii were kept "
                "still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 21),
                "A cache created before opening paragraphs were marked still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 22),
                "A format 22 cache can be loaded without the book line-height cascade");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 23),
                "A cache with stale leading image markers still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 24),
                "A cache that merged EPUB head stylesheets still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 25),
                "A cache that treated a whole Vellum chapter as a heading still matches");
        for (int format : { 26, 27, 28 })
            require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, format),
                    "An EPUB cache with dropped attributes and incorrect Western text still matches");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 1, 29),
                "An EPUB cache without object fallback text still matches");
        require(kobalt::documentCacheChecksum(policy, 1, 16)
                        != kobalt::documentCacheChecksum(policy, 1, 15),
                "An incompatible cache format reused the document cache identity");
        require(epubChecksum != kobalt::documentCacheChecksum(policy, 2, kobalt::epubCacheFormat),
                "An incompatible DOM reused the document cache identity");
        // CREngine leaves books under 30 kB out of its cache.
        const qint64 cachedBytes = 1024 * 1024;
        const auto settings =
                kobalt::qt::object({ { "text_alignment", "left" }, { "bold_reading", "off" } });
        const auto opened = [&](kobalt::EngineDocument &target, const QByteArray &key,
                                const QByteArray &rules, const QJsonObject &saved) {
            target.setDocumentCache(cacheDirectory, key, rules, cachedBytes);
            require(target.open(bytes, QSize(1072, 1328), saved, &error), qPrintable(error));
        };
        {
            kobalt::EngineDocument uncached(kobalt::test::readerFonts());
            require(uncached.open(bytes, QSize(1072, 1328), {}, &error), qPrintable(error));
            require(!uncached.openedFromCache() && !uncached.saveDocumentCache(),
                    "A book without a cache directory used the cache");
        }
        // Old pages can be rebuilt in place only if the parsed book is still valid.
        for (int format : { 26, 27, 28, 29, kobalt::epubCacheFormat }) {
            const bool compatible = format == kobalt::epubCacheFormat;
            QTemporaryDir directory;
            require(directory.isValid(), "Cannot create an upgrade cache directory");
            const auto sharedKey = [&] {
                kobalt::EngineDocument book(kobalt::test::readerFonts());
                book.setDocumentCache(directory.path(), fingerprint, policy, cachedBytes);
                require(book.open(bytes, QSize(1072, 1328), settings, &error), qPrintable(error));
                kobalt::DocumentCacheProbe::legacyPages(book);
                require(book.saveDocumentCache(), "Could not cache the upgrade fixture");
                return kobalt::DocumentCacheProbe(book, format);
            }();
            if (!compatible)
                sharedKey.rekey(directory.path());
            kobalt::EngineDocument upgraded(kobalt::test::readerFonts());
            upgraded.setDocumentCache(directory.path(), fingerprint, policy, cachedBytes);
            require(upgraded.open(bytes, QSize(1072, 1328), settings, &error)
                            && upgraded.openedFromCache() == compatible,
                    "The cached EPUB was not checked against the current parser format");
            require(upgraded.resourceStats()["model_layout_reused"] == false
                            && upgraded.pages() > 1,
                    "The old page list was used without repagination");
            require(upgraded.saveDocumentCache(), "Could not save the upgraded layout");
        }
        kobalt::EngineDocument parsed(kobalt::test::readerFonts());
        opened(parsed, fingerprint, policy, settings);
        require(!parsed.openedFromCache(), "An empty cache restored a book");
        require(parsed.resourceStats()["model_layout_reused"] == false,
                "A cold open reported cached pages");
        require(parsed.saveDocumentCache(), "Cannot save a parsed book to the document cache");
        prepare();
        kobalt::EngineDocument restored(kobalt::test::readerFonts());
        opened(restored, fingerprint, policy, settings);
        require(restored.openedFromCache(), "A saved book was parsed again");
        require(restored.resourceStats()["model_layout_reused"] == true,
                "An unchanged book was paginated again");
        const auto cacheFiles = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(cacheFiles.size() == 1, "A cold save did not create exactly one document cache");
        const auto cachePath = cacheDirectory + "/" + cacheFiles.first();
        const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
        {
            QFile cacheFile(cachePath);
            require(cacheFile.open(QIODevice::ReadWrite)
                            && cacheFile.setFileTime(oldTime, QFileDevice::FileModificationTime),
                    "Cannot set the document cache timestamp");
        }
        require(restored.saveDocumentCache() && restored.saveDocumentCache(),
                "Cannot save an unchanged document cache");
        require(QFileInfo(cachePath).lastModified() == oldTime,
                "An unchanged document cache was rewritten");
        require(restored.pages() == parsed.pages() && restored.title() == parsed.title(),
                "A restored book changed its pages or title");
        for (int i = 0; i < parsed.pages(); ++i)
            require(parsed.go(i) && restored.go(i)
                            && samePixels(parsed.image(i), restored.image(i)),
                    "A restored page differs from the parsed page");
        const auto parsedChapters = parsed.chapters(), restoredChapters = restored.chapters();
        require(parsedChapters.size() == restoredChapters.size(), "A restored book lost chapters");
        for (int i = 0; i < parsedChapters.size(); ++i)
            require(parsedChapters[i].title == restoredChapters[i].title
                            && parsedChapters[i].page == restoredChapters[i].page
                            && parsedChapters[i].position == restoredChapters[i].position,
                    "A restored chapter moved");
        const int middle = parsed.pages() / 2;
        require(restored.goTo(parsed.pageStart(middle)) && restored.page() == middle,
                "A parsed position did not resolve in the restored book");
        const auto prefixSettings =
                kobalt::qt::object({ { "text_alignment", "left" }, { "bold_reading", "bold" } });
        kobalt::EngineDocument emphasized(kobalt::test::readerFonts()),
                emphasizedAgain(kobalt::test::readerFonts()),
                plainAgain(kobalt::test::readerFonts());
        opened(emphasized, fingerprint, policy, prefixSettings);
        require(!emphasized.openedFromCache(), "Bionic reading reused cached normal pagination");
        const auto prefixImage = emphasized.image(0);
        require(emphasized.saveDocumentCache(), "Cannot cache Bionic reading");
        opened(emphasizedAgain, fingerprint, policy, prefixSettings);
        require(emphasizedAgain.openedFromCache()
                        && samePixels(emphasizedAgain.image(0), prefixImage),
                "Cached Bionic reading changed its rendering");
        require(emphasizedAgain.applyAppearance(kobalt::appearance::Patch(settings))
                        && emphasizedAgain.saveDocumentCache(),
                "Cannot cache a book after disabling Bionic reading");
        opened(plainAgain, fingerprint, policy, settings);
        require(plainAgain.openedFromCache(),
                "A mode change saved the wrong document cache identity");
        require(samePixels(plainAgain.image(0), parsed.image(0)),
                "A mode change saved different cached pages");
        // Switching hyphenation or the line breaker must rebuild the layout
        // only once while preserving the parsed document.
        auto justified = settings;
        justified["text_alignment"] = "justify";

        struct Wrapping
        {
            bool smart;
            const char *hyphenation;
        };

        for (auto mode :
             { Wrapping{ false, "off" }, Wrapping{ true, "off" }, Wrapping{ false, "off" },
               Wrapping{ false, "on" }, Wrapping{ true, "on" }, Wrapping{ false, "on" } }) {
            justified["smart_justification"] = mode.smart;
            justified["hyphenation"] = mode.hyphenation;
            {
                kobalt::EngineDocument changed(kobalt::test::readerFonts());
                opened(changed, fingerprint, policy, justified);
                require(changed.openedFromCache()
                                && changed.resourceStats()["model_layout_reused"] == false
                                && changed.saveDocumentCache(),
                        "Justification switch did not rebuild the cached pages");
            }
            kobalt::EngineDocument same(kobalt::test::readerFonts());
            opened(same, fingerprint, policy, justified);
            require(same.resourceStats()["model_layout_reused"] == true,
                    "Unchanged justification rebuilt the cached pages");
        }
        // A different typography reuses the parsed book but lays it out again.
        const auto larger =
                kobalt::qt::object({ { "text_alignment", "left" }, { "font_pixels", 44 } });
        kobalt::EngineDocument parsedLarger(kobalt::test::readerFonts()),
                restoredLarger(kobalt::test::readerFonts());
        parsedLarger.setDocumentCache({}, {}, {}, 0);
        require(parsedLarger.open(bytes, QSize(1072, 1328), larger, &error), qPrintable(error));
        opened(restoredLarger, fingerprint, policy, larger);
        require(restoredLarger.openedFromCache() && restoredLarger.pages() == parsedLarger.pages(),
                "Cached book did not lay out new typography");
        require(restoredLarger.resourceStats()["model_layout_reused"] == false,
                "Changed typography reported cached pages");
        for (int i = 0; i < parsedLarger.pages(); i += 3)
            require(parsedLarger.go(i) && restoredLarger.go(i)
                            && samePixels(parsedLarger.image(i), restoredLarger.image(i)),
                    "A cached book drew different pages with new typography");
        require(restoredLarger.saveDocumentCache(),
                "Cannot save changed typography to the existing cache");
        kobalt::EngineDocument largerAgain(kobalt::test::readerFonts());
        opened(largerAgain, fingerprint, policy, larger);
        require(largerAgain.openedFromCache() && largerAgain.pages() == parsedLarger.pages(),
                "Changed typography was not saved in the document cache");
        require(largerAgain.resourceStats()["model_layout_reused"] == true,
                "Reopening with the saved typography repeated pagination");
        for (int i = 0; i < parsedLarger.pages(); i += 3)
            require(largerAgain.go(i) && samePixels(largerAgain.image(i), parsedLarger.image(i)),
                    "A saved typography change restored different pages");
        kobalt::EngineDocument otherPolicy(kobalt::test::readerFonts()),
                otherBook(kobalt::test::readerFonts());
        opened(otherBook, QByteArray(64, 'b'), policy, settings);
        require(!otherBook.openedFromCache(), "Another fingerprint reused a parsed book");
        require(otherBook.saveDocumentCache(), "Cannot cache another book");
        const auto oldEntries = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(oldEntries.size() == 2, "Cache retained superseded reading modes");
        {
            kobalt::DocumentCacheScope cache(cacheDirectory);
            require(cache.enabled(), "Cannot initialize cache cleanup check");
            require(!ldomDocCache::removeObsolete(
                            Utf8ToUnicode(lString8(fingerprint.constData())),
                            Utf8ToUnicode(lString8(
                                    (cacheDirectory + "/" + oldEntries.first() + ".missing")
                                            .toUtf8()
                                            .constData()))),
                    "Cache cleanup accepted a missing replacement");
        }
        require(QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files) == oldEntries,
                "A missing replacement removed old caches");
        opened(otherPolicy, fingerprint, "changed-policy", settings);
        require(!otherPolicy.openedFromCache(), "A changed cache policy reused a parsed book");
        require(otherPolicy.saveDocumentCache(), "Cannot save the changed cache policy");
        const auto newEntries = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(newEntries.size() == 2 && newEntries != oldEntries,
                "Saving a new cache retained the old policy or removed another book");
        opened(otherPolicy, fingerprint, "changed-policy", settings);
        opened(otherBook, QByteArray(64, 'b'), policy, settings);
        require(otherPolicy.openedFromCache() && otherBook.openedFromCache(),
                "Cache cleanup lost the replacement, another book or their index entries");
    }
    QTemporaryDir compatibilityRoot;
    require(compatibilityRoot.isValid(), "Cannot create the cache compatibility fixture");
    checkCompatibility(bytes, compatibilityRoot.path(), true);
    checkCompatibility(bytes, compatibilityRoot.path(), false);
    puts("PASS: document-cache pixels, chapters, typography, Bionic modes, fingerprints and obsolete entries");
}
