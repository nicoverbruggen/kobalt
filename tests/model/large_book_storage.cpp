#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QGuiApplication>
#include <QTemporaryDir>

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static ldomDocument *document(const EngineDocument &model)
    {
        return model.engine_->getDocument();
    }
};
} // namespace kobalt

namespace {
// 1,000 elements for each chapter, in short paragraphs. CREngine's own limits
// hold the layout records of about 75,000 elements in memory.
test::BookFiles largeBook(int chapters)
{
    const int paragraphs = 1000;
    auto files = test::engineBook(false, chapters, 0);
    QByteArray body;
    for (int index = 0; index < paragraphs; ++index)
        body += "<p>A short line of verse.</p>";
    for (int chapter = 1; chapter <= chapters; ++chapter) {
        const auto number = QByteArray::number(chapter);
        files["OEBPS/c" + QString::fromLatin1(number) + ".xhtml"] =
                "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Chapter " + number
                + "</title></head><body>" + body + "</body></html>";
    }
    return files;
}
} // namespace

// A page turn in a large whole book must find the book's element and layout
// records in memory. When CREngine has to drop some to stay under its limit,
// every lookup from the document root reads them back from the parsed-book
// cache, and CREngine marks that cache stale, so idle time saves it again.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // A device with more than 400 MiB gets 4 times CREngine's own limit, a
    // smaller one 2 times.
    require(unpackedStorageFactor(448932) == 4, "A Kobo Clara BW must get factor 4");
    require(unpackedStorageFactor(400 * 1024 + 1) == 4 && unpackedStorageFactor(400 * 1024) == 2
                    && unpackedStorageFactor(250000) == 2,
            "A device with 256 MB must get factor 2");
    require(unpackedStorageFactor(-1) == 4, "Unknown memory must give factor 4");
    require(totalMemoryKib("MemTotal:         448932 kB\nMemFree:          178752 kB\n"
                           "MemAvailable:     287404 kB\n")
                    == 448932,
            "MemTotal was not read");
    require(totalMemoryKib("MemFree: 178752 kB\n") == -1 && totalMemoryKib({}) == -1,
            "A missing MemTotal must read as unknown");

    QTemporaryDir directory;
    require(directory.isValid(), "No temporary directory");
    // 120,000 elements fit on every device. 400,000 are over the limit of the
    // largest factor: the engine drops records there, but records that the
    // cache already has, so the cache must stay current as well.
    for (int chapters : { 120, 400 }) {
        const auto files = largeBook(chapters);
        EngineDocument model(test::readerFonts());
        model.setDocumentCache(directory.filePath(QString::number(chapters)), "large-book-storage",
                               "test", 512LL * 1024 * 1024);
        QString error;
        require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                    { 600, 800 }, {}, &error),
                qPrintable(error));
        require(model.pages() > 1000, "The fixture must lay out as a long book");
        for (int step = 0; !model.saveDocumentCacheStep(20); ++step)
            require(step < 100000, "The parsed-book cache was not saved");
        auto *document = ReaderLocationProbe::document(model);
        require(!document->isCacheFileStale(), "The saved parsed-book cache must be current");

        for (int percent : { 2, 50, 95 }) {
            const int page = model.pages() * percent / 100;
            require(model.go(page), "The book did not move to the page");
            // One lookup in the move must give what a lookup of the page start gives.
            require(model.pageStart(page) == model.position(),
                    "A move must leave the position at the page top");
            require(!model.image(page).isNull(), "The page was not drawn");
            model.pageLinks();
            require(!document->isCacheFileStale(),
                    "A page turn must not make the saved parsed-book cache stale");
        }
    }
    return 0;
}
