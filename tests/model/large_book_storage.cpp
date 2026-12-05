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
// 120,000 elements in short paragraphs. CREngine's own limits hold the layout
// records of about 75,000 elements in memory.
test::BookFiles largeBook()
{
    const int chapters = 120, paragraphs = 1000;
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
    const auto files = largeBook();
    EngineDocument model(test::readerFonts());
    model.setDocumentCache(directory.filePath("cache"), "large-book-storage", "test",
                           512LL * 1024 * 1024);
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
        require(!model.image(page).isNull(), "The page was not drawn");
        model.pageLinks();
        require(!document->isCacheFileStale(),
                "A page turn must not drop element or layout records of the book from memory");
    }
    return 0;
}
