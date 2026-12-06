#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "koblaze.h"
#include <QGuiApplication>

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static ColumnView *view(const EngineDocument &model) { return model.engine_.get(); }
};
} // namespace kobalt

namespace {
// Chapters whose boxes do not all sit one below the other: a chapter pulled
// up over the one before it, chapters without a box and, with `floats`, floats
// that end below their chapter. The draw walks every spine item when one of
// them has such a float.
test::BookFiles book(int chapters, bool floats)
{
    auto files = test::engineBook(false, chapters, 0);
    const QByteArray text = "<p>A reader keeps the chapter ready and turns the page.</p>";
    for (int chapter = 1; chapter <= chapters; ++chapter) {
        QByteArray body;
        for (int index = 0; index < 12 + chapter % 7 * 9; ++index)
            body += text;
        switch (chapter % 6) {
        case 1:
            if (floats)
                body += "<div style=\"float:left;width:40%;height:900px;background:#bbbbbb\">"
                        "A float that ends below its chapter.</div><p>After the float.</p>";
            break;
        case 2:
            body = "<div style=\"margin-top:-120px;background:#dddddd\">" + body + "</div>";
            break;
        case 3:
            body += "<table><tr><td>One</td><td>Two</td></tr><tr><td>Three</td><td>Four</td></tr>"
                    "</table>";
            break;
        case 4:
            body = chapter % 12 == 4 ? QByteArray()
                                     : "<div style=\"display:none\">" + body + "</div>";
            break;
        default:
            break;
        }
        const auto number = QByteArray::number(chapter);
        files["OEBPS/c" + QString::fromLatin1(number) + ".xhtml"] =
                "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Chapter " + number
                + "</title></head><body>" + body + "</body></html>";
    }
    return files;
}

QByteArray found(ldomDocument *document, lvPoint point, int direction)
{
    return UnicodeToUtf8(document->createXPointer(point, direction).toString()).c_str();
}

// Every lookup and every page must be the same with the rows of the spine
// items as with CREngine's walk over all of them.
void compare(EngineDocument &model)
{
    auto *view = ReaderLocationProbe::view(model);
    auto *document = view->getDocument();
    const int width = view->GetWidth();
    const int directions[] = { PT_DIR_EXACT,
                               PT_DIR_SCAN_FORWARD,
                               PT_DIR_SCAN_BACKWARD,
                               PT_DIR_SCAN_FORWARD_LOGICAL_FIRST,
                               PT_DIR_SCAN_FORWARD_LOGICAL_LAST,
                               PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST,
                               PT_DIR_SCAN_BACKWARD_LOGICAL_LAST };
    const int builds = document->koblazeChildRowsBuilds();
    for (int page = 0; page < model.pages(); ++page) {
        const auto *info = view->getPageList()->get(page);
        const int rows[] = { info->start - 1, info->start, info->start + info->height / 2,
                             info->start + info->height - 1, info->start + info->height };
        for (int y : rows) {
            for (int x : { 0, width / 4, width / 2, width - 1 }) {
                for (int direction : directions) {
                    const auto fast = found(document, lvPoint(x, y), direction);
                    koblazeWalkAllSpineItems(true);
                    const auto walked = found(document, lvPoint(x, y), direction);
                    koblazeWalkAllSpineItems(false);
                    if (fast != walked)
                        fprintf(stderr, "page %d point %d,%d direction %d: %s, the walk gives %s\n",
                                page, x, y, direction, fast.constData(), walked.constData());
                    require(fast == walked, "A lookup did not give what the walk gives");
                }
            }
        }
        model.releaseImages();
        const QImage fast = model.image(page).copy();
        koblazeWalkAllSpineItems(true);
        model.releaseImages();
        const QImage walked = model.image(page).copy();
        koblazeWalkAllSpineItems(false);
        require(!fast.isNull() && fast == walked, "A page was not drawn as the walk draws it");
    }
    const int after = document->koblazeChildRowsBuilds();
    require(after >= 1 && after <= builds + 1,
            "The rows of the spine items must be collected once for a layout");
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    setChapterModeOverride(0);
    for (int variant : { 15, 40, -40 }) {
        const int chapters = qAbs(variant);
        const auto files = book(chapters, variant < 0);
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                    { 600, 800 }, {}, &error),
                qPrintable(error));
        require(model.pages() > chapters, "The fixture must give each chapter a page");
        if (chapters < 16) {
            // Too few spine items to keep rows for.
            auto *document = ReaderLocationProbe::view(model)->getDocument();
            found(document, lvPoint(0, 100), PT_DIR_SCAN_FORWARD_LOGICAL_FIRST);
            require(document->koblazeChildRowsBuilds() == 0, "A short book must not collect rows");
            continue;
        }
        compare(model);
        // A new layout moves every spine item.
        model.resize({ 480, 700 });
        require(model.pages() > chapters, "The book was not laid out for the new size");
        compare(model);
    }
    setChapterModeOverride(-1);
    return 0;
}
