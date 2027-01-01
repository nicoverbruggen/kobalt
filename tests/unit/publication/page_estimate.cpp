#include "check.h"
#include "page_checksum.h"
#include "epub_fixture.h"
#include "book_fixtures.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/reader_locations.h"
#include "engine/blaze/adapter/reader_render_callback.h"
#include "engine/blaze/adapter/reader_source.h"
#include "publication/page_estimate.h"
#include "reading/opening_job.h"
#include "support/reading_density.h"
#include "render/page_content.h"
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <lvdocview.h>
#include <textlang.h>

using namespace kobalt;

namespace kobalt {
// Reads the spine items of an open book, for the comparison with real pages.
struct ReaderLocationProbe
{
    static QString estimateLayout(EngineDocument &model)
    {
        require(model.initializeFonts(), "Cannot register estimate test fonts");
        return model.estimateKey(model.settingsState());
    }

    static QString legacyEstimateLayout(const EngineDocument &model, int format = 0)
    {
        auto key = model.estimateKeyInput_;
        if (format)
            key["parser_format"] = format;
        else
            key.remove("parser_format");
        const auto json = QJsonDocument(key).toJson(QJsonDocument::Compact);
        return QString::fromLatin1(
                QCryptographicHash::hash(json, QCryptographicHash::Sha1).toHex().left(16));
    }

    // Exercises the nested layout used during reflow and saved-position resolution.
    static bool layoutSliceWithCancelledCaller(EngineDocument &model, bool duringExtension)
    {
        OpeningCallback caller(model.engine_, {},
                               [&] { return !duringExtension || model.sliceExtra_ > 0; });
        return model.layoutSlice(model.sliceFirst_, model.sliceForcedEnd_);
    }

    static bool callbacksDetached(const EngineDocument &model)
    {
        if (model.engine_ && model.engine_->getCallback())
            return false;
        if (model.ahead_ && !callbacksDetached(*model.ahead_))
            return false;
        if (model.full_ && !callbacksDetached(*model.full_))
            return false;
        for (const auto &kept : model.kept_)
            if (!callbacksDetached(*kept.document))
                return false;
        return true;
    }

    static ReaderSource &source(EngineDocument &model) { return *model.source_; }

    // How many positions have their place in the text of a spine item.
    static int textPlaces(const EngineDocument &model)
    {
        return int(model.source_->book->places.size());
    }

    static double measure(const EngineDocument &model, const QString &position)
    {
        return model.textFraction(spineItemIndex(position), position);
    }

    static bool sharedText(const EngineDocument &model)
    {
        return model.full_ && model.source_->book == model.full_->source_->book
                && model.source_ != model.full_->source_;
    }

    static bool mayContain(const EngineDocument &model, int item, const QString &pattern)
    {
        return model.mayContain(item, pattern);
    }

    static QStringList items(const EngineDocument &model)
    {
        QStringList result;
        auto *root = model.engine_->getDocument()->nodeFromXPath(U"/body");
        for (int i = 0; root && i < root->getChildCount(); ++i) {
            auto *fragment = root->getChildNode(i);
            if (fragment->isElement() && fragment->isNodeName("DocFragment"))
                result.append(QString::fromUtf8(
                        UnicodeToUtf8(fragment->getAttributeValue("Source")).c_str()));
        }
        return result;
    }

    static QByteArray source(const EngineDocument &model, const QString &href)
    {
        auto stream = model.engine_->getDocument()->getContainer()->OpenStream(
                Utf8ToUnicode(href.toUtf8().constData()).c_str(), LVOM_READ);
        if (stream.isNull() || stream->GetSize() > 64 * 1024 * 1024)
            return {};
        QByteArray bytes(int(stream->GetSize()), '\0');
        lvsize_t read = 0;
        if (stream->Read(bytes.data(), bytes.size(), &read) != LVERR_OK
            || read != lvsize_t(bytes.size()))
            return {};
        return bytes;
    }

    // The page estimate of the book and the state of the layout in chapter
    // mode, for the checks of the observations.
    static const PageMap &map(const EngineDocument &model)
    {
        return model.source_->pageEstimate.map;
    }

    // For a change of the map that reading would make later.
    static PageMap &editMap(EngineDocument &model) { return model.source_->pageEstimate.map; }

    static QVector<qint64> spineBytes(const EngineDocument &model) { return model.spineBytes(); }

    static bool fragmentsPending(const EngineDocument &model, const QString &path)
    {
        return model.source_->boundaries.pendingTocFragments.contains(path);
    }

    static std::unique_ptr<ReaderSession> chapterActionSession(EngineDocument &engine,
                                                               const QJsonObject &marks)
    {
        auto session = std::unique_ptr<ReaderSession>(
                new ReaderSession(std::shared_ptr<Engine>(&engine, [](Engine *) { }), {}));
        session->scheduler.beginOpening(std::make_shared<SourceLease>());
        session->frame.chapters = engine.chapters();
        session->frame.state["main_text_marks"] = marks;
        engine.mainTextMarks = marks;
        return session;
    }

    static int windowFirst(const EngineDocument &model) { return model.windowFirst_; }

    static int windowLast(const EngineDocument &model) { return model.windowLast_; }

    static int sliceFirst(const EngineDocument &model) { return model.sliceFirst_; }

    static int sliceEnd(const EngineDocument &model) { return model.sliceEnd_; }

    static int sliceSize(const EngineDocument &model) { return model.sliceSize(); }

    static int visiblePages(const EngineDocument &model) { return model.visiblePages_; }

    static int spineItemText(const EngineDocument &model) { return model.spineItemText(); }

    static bool layoutSlice(EngineDocument &model, int first) { return model.layoutSlice(first); }

    // Without a recorded start, a turn back lays out a slice that ends where
    // this one starts.
    static void forgetSliceStarts(EngineDocument &model) { model.sliceHistory_.clear(); }

    // The characters in the slice that a search has its layout in, or 0.
    static int searchedSlice(const EngineDocument &model)
    {
        const auto *document = model.lookupUnit_.document.get();
        return document ? document->sliceEnd_ - document->sliceFirst_ : 0;
    }

    static int lastTurn(const EngineDocument &model) { return model.lastTurn_; }

    static int searchStart(const EngineDocument &model)
    {
        const auto *document = model.lookupUnit_.document.get();
        return document ? document->sliceFirst_ : -1;
    }

    static const EngineDocument *ahead(const EngineDocument &model) { return model.ahead_.get(); }

    static void fillSpareUnits(EngineDocument &model)
    {
        // A crossing can already have retained the cover as the neighbour.
        if (!model.ahead_)
            require(model.openAhead(2, {}, 2), "Cannot open a neighbour");
        require(model.openAhead(3, {}, 3) && model.kept_.size() == 1,
                "The previous neighbour must be kept");
        require(model.openLookupUnit(4, {}, 4), "Cannot open a lookup unit");
    }

    static bool hasChapter(const EngineDocument &model, int item)
    {
        const auto contains = [item](const EngineDocument &document) {
            return document.windowFirst_ <= item && item <= document.windowLast_;
        };
        if (contains(model) || (model.ahead_ && contains(*model.ahead_)))
            return true;
        for (const auto &unit : model.kept_)
            if (contains(*unit.document))
                return true;
        return false;
    }

    static const LVDocView *view(const EngineDocument &model) { return model.engine_.get(); }

    // The document of the whole book that Hybrid rendering prepared.
    static const LVDocView *fullView(const EngineDocument &model)
    {
        return model.full_ ? model.full_->engine_.get() : nullptr;
    }

    static void omitPreparedChapter(EngineDocument &model)
    {
        auto *body = model.full_->engine_->getDocument()->nodeFromXPath(U"/body");
        require(body, "The prepared document must have a body");
        while (body->getChildCount())
            body->removeLastChild();
    }

    static void forgetRefusedFullDocument(EngineDocument &model) { model.fullFailed_.clear(); }

    // The place of `position` in its spine item, read from its XHTML.
    static double readTextFraction(const EngineDocument &model, int item, const QString &position)
    {
        PageEstimateFraction value;
        require(model.readTextFraction(item, position, false, {}, value),
                "Could not scan the unloaded chapter");
        return value.fraction;
    }

    // Drops the saved part of the page estimate record, so that the next
    // state() makes it again.
    static void forgetRecord(EngineDocument &model)
    {
        model.source_->pageEstimate.record = {};
        model.source_->pageEstimate.wholeRecord = {};
    }

    static int retired(const EngineDocument &model) { return int(model.retired_.size()); }

    static QVector<int> spineItemStarts(const EngineDocument &model)
    {
        return model.spineItemStarts(0, model.spineItemCount_ - 1);
    }

    // The same through positionOf(), one spine item at a time.
    static QVector<int> spineItemStartsByLocation(const EngineDocument &model)
    {
        QStringList starts;
        for (const auto &href : model.spineItems()) {
            Location start;
            start.href = href;
            starts.append(model.positionOf(start));
        }
        auto pages = model.pagesOf(starts);
        for (int i = pages.size() - 1; i >= 0; --i) {
            if (pages[i] < 0 && !starts[i].isEmpty())
                pages[i] = i + 1 < pages.size() ? pages[i + 1] : model.pages();
        }
        return pages;
    }

    // True when the prepared whole book knows where its spine items start.
    static bool wholeBookStartsFound(const EngineDocument &model)
    {
        return model.full_ && !model.full_->source_->pageEstimate.wholeKey.isEmpty();
    }

    static void abandonFullBuild(EngineDocument &model) { model.dropSideDocuments(); }

    static bool measurePlace(EngineDocument &model, const std::function<bool()> &current)
    {
        return model.measureChapterPlaces(current);
    }

    static int measuredPlaces(const EngineDocument &model)
    {
        return model.source_->pageEstimate.chapterPlaces;
    }
};
} // namespace kobalt

namespace {
using Probe = ReaderLocationProbe;
using F = PageEstimateFeatures;

// The page of the survey and of the checks: a seven-inch screen with a
// large font.
struct Page
{
    int font = 44, margin = 80, spacing = 150;
    QSize viewport{ 1264, 1680 };

    QJsonObject settings() const
    {
        return { { "font_pixels", font },         { "margin_pixels", margin },
                 { "top_margin_pixels", margin }, { "bottom_margin_pixels", margin },
                 { "line_spacing", spacing },     { "line_spacing_version", 1 } };
    }

    PageEstimateLayout layout() const
    {
        PageEstimateLayout layout;
        layout.fontSize = font;
        layout.lineHeight = font * spacing / 100.0;
        layout.width = viewport.width() - 2 * margin;
        layout.height = viewport.height() - 2 * margin;
        layout.indent = font;
        return layout;
    }
};

void batchedTextFractions()
{
    const QByteArray xhtml =
            "<html><head><title>skip</title></head><body><p>one <i>two</i> three&#x1f680; "
            "<rt>ignore</rt>four</p><p> five&#x3000;six</p></body></html>";
    // There are 34 source characters. The ruby annotation contributes to the
    // character fraction, but not to the logical word count.
    const QVector<PageEstimatePosition> paths{
        { "/body/p[2]/text().6" },  { "/body/p/text()[2].7", true }, { "/body/p/i" },
        { "/body/p/text()[2].7" },  { "/body/p/text()[3].999" },     { "/body/p[2]/text().3" },
        { "/body/p[2]/text().6" },  { "/body/p/i/missing" },         { "/body/p[2]/text()[9]" },
        { "/body/missing/text()" },
    };
    const int characters[] = { 30, 13, 3, 14, 25, 28, 30, 3, 25, 0 };
    const int words[] = { 5, 3, 1, 3, 4, 5, 5, 1, 4, 0 };
    const auto fractions = pageEstimateTextFractions(xhtml, paths);
    require(fractions.size() == paths.size(), "A duplicate or missing path lost its result");
    for (int i = 0; i < paths.size(); ++i)
        require(fractions[i].fraction == characters[i] / 34.0
                        && fractions[i].wordsBefore == words[i],
                qPrintable("Wrong source fraction or word prefix for " + paths[i].path));

    const auto empty = pageEstimateTextFractions("<html><body> </body></html>", paths);
    const auto longText =
            "<html><body><p>one</p><p>" + QByteArray(50000, 'a') + "</p></body></html>";
    int checks = 0;
    const auto stopped = pageEstimateTextFractions(longText, paths, [&] { return ++checks < 2; });
    require(checks >= 2 && stopped.size() == paths.size() && empty.size() == paths.size(),
            "Batch cancellation missed a long text node");
    for (int i = 0; i < paths.size(); ++i)
        require(stopped[i].fraction < 0 && stopped[i].wordsBefore < 0 && empty[i].fraction < 0
                        && empty[i].wordsBefore < 0,
                "A cancelled or empty chapter published a partial fraction");
}

void blocks()
{
    const QByteArray named =
            "<html><body><p>caf&eacute; &amp; reader&rsquo;s&nbsp;book</p><p>end</p></body></html>";
    const auto literal =
            QByteArray("<html><body><p>café &amp; reader’s&#160;book</p><p>end</p></body></html>");
    const auto expected = measurePageEstimate(literal);
    const QString position = "/body/p/text().17";
    qint64 expectedWords = -1;
    const auto expectedFraction =
            pageEstimateTextFraction(literal, position, false, &expectedWords);
    for (const auto &prefix :
         { QByteArray(), QByteArray("<!DOCTYPE html SYSTEM 'xhtml11.dtd'>") }) {
        const auto chapter = prefix + named;
        PageEstimateMeasurer measurer;
        const int split = chapter.indexOf("&eacute;") + 3;
        measurer.feed(chapter.left(split), false);
        measurer.feed(chapter.mid(split), true);
        const auto &actual = measurer.item();
        require(actual.parsed && actual.characters == expected.characters
                        && actual.words == expected.words
                        && actual.blocks.size() == expected.blocks.size()
                        && actual.blocks.first().width == expected.blocks.first().width,
                "Named entities must measure like literal text across a chunk boundary");
        qint64 words = -1;
        const auto fraction = pageEstimateTextFraction(chapter, position, false, &words);
        require(expectedFraction > 0 && fraction == expectedFraction && words == expectedWords,
                "Named entities changed a position in the same text node");
    }

    const QByteArray xhtml =
            "<html><head><title>Skipped title</title><style>p{}</style></head><body>"
            "<h1>Head</h1><p>One  two\n three</p><p>Line<br/>next</p><blockquote><p>Quoted</p>"
            "</blockquote><hr/><p><img src=\"a.png\"/></p><table><tr><td>Cell</td></tr></table>"
            "<ul><li>Item</li></ul></body></html>";
    const auto item = measurePageEstimate(xhtml);
    require(item.parsed, "Well-formed XHTML must parse");
    require(item.characters == 4 + 13 + 8 + 6 + 4 + 4,
            "The text counts with one space between words, without the head");
    require(item.blocks.size() == 9, "Each paragraph, line, rule, image and cell is one block");
    require(item.blocks[0].kind == PageEstimateBlock::Heading && item.blocks[0].scale > 1,
            "A heading has a larger font");
    require(item.blocks[1].kind == PageEstimateBlock::Text, "A paragraph is prose");
    require(item.blocks[2].kind == PageEstimateBlock::Line
                    && item.blocks[3].kind == PageEstimateBlock::Line,
            "The text before and after a line break are lines of verse");
    require(item.blocks[4].depth == 1 && item.blocks[4].quotes == 1, "A quotation is indented");
    require(item.blocks[5].kind == PageEstimateBlock::Rule
                    && item.blocks[6].kind == PageEstimateBlock::Image,
            "Rules and images are blocks");
    require(item.blocks[7].kind == PageEstimateBlock::Cell && item.blocks[7].rows == 1,
            "Text in a table is a cell of a row");
    require(item.blocks[8].listItems == 1 && item.blocks[8].depth == 1,
            "A list item is counted and indented");
    require(item.blocks.last().end == item.characters, "The last block ends the text");
    require(!measurePageEstimate("<html><body><p>Open").parsed, "Malformed XHTML must be reported");
    const auto ruby = measurePageEstimate(
            "<html><body><p><ruby>One<rt><svg xmlns='http://www.w3.org/2000/svg'>"
            "<title>Ignore this</title></svg></rt> two<rt>Ignore this</rt></ruby> three</p>"
            "</body></html>");
    require(ruby.parsed && ruby.words == 3,
            "An SVG in a ruby annotation must not hide following words from the count");

    // Inline markup forces small text tokens. Compare the same characters
    // in long runs, with spaces and word connectors at every batch offset.
    for (int pad = 0; pad < 16; ++pad) {
        const auto text = QByteArray(pad, 'M')
                + " A long sentence about wide Words and thin letters.  Two spaces "
                  "reader's one-two   café -- new\nline 日本語 and one final trailing space ";
        QByteArray split;
        const auto units = QString::fromUtf8(text);
        for (const auto c : units)
            split += "<span>" + QString(c).toUtf8() + "</span>";
        for (const auto tag : { "p", "h1", "h3" }) {
            const auto open = QByteArray("<body><") + tag + ">";
            const auto close = QByteArray("</") + tag + "></body>";
            const auto run = measurePageEstimate(open + text + close);
            const auto scalar = measurePageEstimate(open + split + close);
            require(run.parsed && scalar.parsed && run.blocks.size() == 1
                            && scalar.blocks.size() == 1 && run.words == scalar.words
                            && run.characters == scalar.characters
                            && run.blocks.first().width == scalar.blocks.first().width,
                    "Text grouping changed an estimate");
        }
    }

    // Parts of any size give the same result as the whole.
    for (const int size : { 1, 7, 64 }) {
        PageEstimateMeasurer measurer;
        for (int at = 0; at < xhtml.size(); at += size)
            measurer.feed(xhtml.mid(at, size), at + size >= xhtml.size());
        require(measurer.done(), "The measurer must finish with the last part");
        const auto &parts = measurer.item();
        require(parts.characters == item.characters && parts.blocks.size() == item.blocks.size(),
                "Reading in parts must give the same blocks");
        for (int i = 0; i < parts.blocks.size(); ++i)
            require(parts.blocks[i].width == item.blocks[i].width
                            && parts.blocks[i].kind == item.blocks[i].kind,
                    "Reading in parts must give the same widths");
    }

    // Engine text positions count Unicode code points, including characters
    // outside the basic multilingual plane.
    const auto passage = QStringLiteral("<html><body><p>😀😀 go west</p></body></html>").toUtf8();
    qint64 words = -1;
    require(pageEstimateTextFraction("<html><body><p> </p></body></html>", "/body/p", false, &words)
                            == -1
                    && words == -1,
            "A chapter with only whitespace has no text fraction");
    require(pageEstimateTextFraction(passage, "/body/p", false, &words) == 0 && words == 0,
            "The first paragraph must start at zero words and zero fraction");
    const auto halfway = pageEstimateTextFraction(passage, "/body/p/text().5", false, &words);
    require(qAbs(halfway - 0.5) < 0.000001 && words == 1,
            "Supplementary characters changed the estimated place or word count at a source anchor");

    const auto layout = Page().layout();
    const auto prose = measurePageEstimate("<body><p>" + QByteArray(4000, 'a') + "</p></body>");
    const auto verse =
            measurePageEstimate("<body><p>" + QByteArray("a<br/>").repeated(4000) + "</p></body>");
    const auto model = PageEstimateModel::reference();
    require(model.lines(pageEstimateFeatures(verse, layout))
                    > 10 * model.lines(pageEstimateFeatures(prose, layout)),
            "Short lines need more pages than the same characters as prose");
    auto wide = layout;
    wide.width *= 2;
    require(pageEstimateFeatures(prose, wide).value[F::ProseLines]
                    < pageEstimateFeatures(prose, layout).value[F::ProseLines],
            "A wider page needs fewer lines");
    require(pageEstimateFeatures(prose, PageEstimateLayout()).value[F::ProseLines] == 0,
            "No layout, no estimate");
}

// One book for the survey and the checks: the measured spine items and
// their real pages in a layout of the whole book.
struct Book
{
    QString name;
    int pages = 0;
    QVector<PageEstimateItem> items;
    QVector<qint64> bytes;
    QVector<int> starts;
    qint64 measureMs = 0, openMs = 0;
    // The largest time of one measured part, in microseconds.
    qint64 partUs = 0;

    int real(int item) const
    {
        return (item + 1 < starts.size() ? starts[item + 1] : pages) - starts[item];
    }
};

Book load(const QString &name, const QByteArray &bytes, const Page &page)
{
    EngineDocument model(test::readerFonts());
    QString error;
    QElapsedTimer timer;
    timer.start();
    require(model.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
    Book book;
    book.name = name;
    book.openMs = timer.elapsed();
    book.pages = model.pages();
    const auto items = Probe::items(model);
    QStringList starts;
    for (const auto &href : items) {
        Location location;
        location.href = href;
        starts.append(model.positionOf(location));
    }
    const auto pages = model.pagesOf(starts);
    // A spine item without a page, such as an empty one, starts where the
    // next one starts.
    for (int i = pages.size() - 1; i >= 0; --i)
        book.starts.prepend(pages[i] >= 0 ? pages[i]
                                          : (book.starts.isEmpty() ? book.pages : book.starts[0]));
    QVector<QByteArray> sources;
    for (const auto &href : items) {
        sources.append(Probe::source(model, href));
        book.bytes.append(sources.last().size());
    }
    timer.restart();
    QElapsedTimer part;
    for (const auto &source : sources) {
        PageEstimateMeasurer measurer;
        constexpr int size = pageEstimatePart;
        for (int at = 0; !measurer.done(); at += size) {
            part.start();
            measurer.feed(source.mid(at, size), at + size >= source.size());
            book.partUs = qMax(book.partUs, part.nsecsElapsed() / 1000);
        }
        book.items.append(measurer.item());
    }
    book.measureMs = timer.elapsed();
    return book;
}

PageMap mapOf(const Book &book, const PageEstimateLayout &layout, const PageEstimateModel &prior)
{
    PageMap map;
    map.reset(book.bytes);
    map.setPrior(prior);
    map.setLayout(layout, 0);
    for (int i = 0; i < book.items.size(); ++i)
        map.setMeasured(i, book.items[i]);
    return map;
}

// The model fitted on whole spine items of `books`, without `skip`.
PageEstimateModel fitted(const QVector<Book> &books, const PageEstimateLayout &layout, int skip)
{
    PageEstimateFit fit;
    const double page = layout.linesPerPage();
    for (int b = 0; b < books.size(); ++b) {
        if (b == skip)
            continue;
        for (int i = 0; i < books[b].items.size(); ++i) {
            auto features = pageEstimateFeatures(books[b].items[i], layout);
            features.value[F::Starts] = page;
            fit.add(features, books[b].real(i) * page);
        }
    }
    double none[F::Count];
    for (auto &value : none)
        value = 1e-9;
    return fit.solve(PageEstimateModel(), none);
}

// The page estimate of the first version: typical character widths and
// fixed line and image heights, without a fit, rounded up for each item.
double firstVersion(const PageEstimateItem &item, const PageEstimateLayout &layout)
{
    double height = 0;
    for (const auto &block : item.blocks) {
        const double line = layout.lineHeight * block.scale;
        if (block.kind == PageEstimateBlock::Image) {
            height += layout.height / 2;
            continue;
        }
        if (block.kind == PageEstimateBlock::Rule) {
            height += line;
            continue;
        }
        const double available =
                qMax(layout.fontSize * 4, layout.width - block.depth * 2 * layout.fontSize);
        const double text = block.width * layout.fontSize + layout.indent;
        height += qMax(1.0, std::ceil(text / available)) * line;
    }
    return std::ceil(qMax(0.05, height / layout.height));
}

struct Error
{
    // At the start of each spine item after the ones that have a layout:
    // the largest and the mean distance in pages and in percent of the book,
    // and the estimated total in percent of the real one.
    double worstPages = 0, meanPages = 0, worstPercent = 0, meanPercent = 0, total = 0;
};

// `start(i)` is the estimated start page of item i, `total` the estimated
// total. Items up to `known` have a layout.
template <typename Start>
Error error(const Book &book, int known, double total, Start start)
{
    Error result;
    result.total = 100 * total / book.pages;
    int count = 0;
    for (int i = known + 1; i < book.items.size(); ++i) {
        const double pages = std::fabs(start(i) - book.starts[i]);
        const double percent =
                std::fabs(100 * start(i) / total - 100.0 * book.starts[i] / book.pages);
        result.worstPages = qMax(result.worstPages, pages);
        result.worstPercent = qMax(result.worstPercent, percent);
        result.meanPages += pages;
        result.meanPercent += percent;
        ++count;
    }
    if (count) {
        result.meanPages /= count;
        result.meanPercent /= count;
    }
    return result;
}

// The spine item that holds the page at `fraction` of the book.
int itemAt(const Book &book, double fraction)
{
    int item = 0;
    while (item + 1 < book.starts.size() && book.starts[item + 1] <= fraction * book.pages)
        ++item;
    return item;
}

// The page estimate after reading up to `fraction` of the book: the items
// before the reading position have a real layout. The item at the position
// counts as unknown, which is less than chapter mode knows.
Error calibrated(const Book &book, const PageEstimateLayout &layout, const PageEstimateModel &prior,
                 double fraction, qint64 *updateUs = nullptr)
{
    auto map = mapOf(book, layout, prior);
    if (fraction < 0)
        return error(book, -1, map.total(), [&](int i) { return map.pagesBefore(i); });
    const int known = itemAt(book, fraction);
    QElapsedTimer timer;
    for (int i = 0; i < known; ++i) {
        timer.start();
        map.observe(i, 0, 1, 1, book.real(i));
        if (updateUs)
            *updateUs = qMax(*updateUs, timer.nsecsElapsed() / 1000);
    }
    return error(book, known, map.total(), [&](int i) { return map.pagesBefore(i); });
}

// The rough pages of the first chapter mode: the bytes of each spine item
// times the pages per byte of the spine item at the reading position.
Error bytes(const Book &book, double fraction)
{
    const int known = itemAt(book, fraction);
    const double perByte = double(book.real(known)) / qMax<qint64>(1, book.bytes[known]);
    QVector<double> starts{ 0 };
    for (const auto size : book.bytes)
        starts.append(starts.last() + size * perByte);
    return error(book, known, starts.last(), [&](int i) { return starts[i]; });
}

void print(const QString &book, const char *read, const char *method, const Error &e)
{
    std::printf("R|%s|%s|%s|%.0f|%.1f|%.2f|%.2f|%.1f\n", qPrintable(book), read, method,
                e.worstPages, e.meanPages, e.worstPercent, e.meanPercent, e.total);
}

// With a folder argument, reports each EPUB in it and requires nothing.
//
// Lines starting with B: name, spine items, real pages, ms to open the whole
// book, ms to measure all spine items, the largest µs of one part,
// the largest µs of one observation.
//
// Lines starting with R: name, read part of the book, method, then the
// error at the start of each spine item after the reading position: worst
// and mean in pages, worst and mean in percent of the book, and the
// estimated total in percent of the real one. Methods: `first` is the
// first estimator, `bytes` the rough pages of the first chapter mode,
// `model` this estimator with weights fitted on the other books of the
// folder, or on the reference books with --reference.
//
// --fit prints the weights fitted on all books of the folder.
// --small uses a six-inch page with a smaller font.
void survey(const QString &path, const QStringList &options)
{
    Page page;
    if (options.contains("--small")) {
        page.font = 32;
        page.margin = 48;
        page.viewport = { 1072, 1448 };
    }
    const auto layout = page.layout();
    const QDir folder(path);
    QVector<Book> books;
    for (const auto &name : folder.entryList({ "*.epub" }, QDir::Files, QDir::Name)) {
        QFile file(folder.filePath(name));
        if (file.open(QIODevice::ReadOnly))
            books.append(load(name.left(name.size() - 5), file.readAll(), page));
    }
    if (options.contains("--fit")) {
        const auto model = fitted(books, layout, -1);
        std::printf("W");
        for (const double weight : model.weight)
            std::printf("|%.3f", weight);
        std::printf("\n");
        return;
    }
    const bool reference = options.contains("--reference");

    const struct
    {
        const char *name;
        double fraction;
    } reads[] = { { "none", -1 }, { "1", 0.01 }, { "5", 0.05 }, { "20", 0.2 }, { "50", 0.5 } };

    for (int b = 0; b < books.size(); ++b) {
        const auto &book = books[b];
        const auto prior = reference ? PageEstimateModel::reference() : fitted(books, layout, b);
        qint64 updateUs = 0;
        for (const auto &read : reads) {
            if (read.fraction < 0) {
                QVector<double> starts{ 0 };
                for (const auto &item : book.items)
                    starts.append(starts.last() + firstVersion(item, layout));
                print(book.name, read.name, "first",
                      error(book, -1, starts.last(), [&](int i) { return starts[i]; }));
            } else {
                print(book.name, read.name, "bytes", bytes(book, read.fraction));
            }
            print(book.name, read.name, "model",
                  calibrated(book, layout, prior, read.fraction, &updateUs));
        }
        std::printf("B|%s|%d|%d|%lld|%lld|%lld|%lld\n", qPrintable(book.name),
                    int(book.items.size()), book.pages, (long long)book.openMs,
                    (long long)book.measureMs, (long long)book.partUs, (long long)updateUs);
    }
}

// The page map on the checked-in book: stable, exact when every spine item
// has a layout, better or as good with observations, and within a bound
// before any.
void map(const Book &book, const PageEstimateLayout &layout)
{
    const auto model = PageEstimateModel::reference();
    const auto first = mapOf(book, layout, model), second = mapOf(book, layout, model);
    for (int i = 0; i <= book.items.size(); ++i)
        require(first.pagesBefore(i) == second.pagesBefore(i), "The estimate must be stable");

    const auto before = calibrated(book, layout, model, -1);
    std::printf("fixture: %d pages, estimate %.1f%%, worst %.0f pages (%.2f%%), mean %.2f%%\n",
                book.pages, before.total, before.worstPages, before.worstPercent,
                before.meanPercent);
    // The bound of this book: 5 percent of the book for each spine item start
    // and 15 percent for the total.
    require(before.worstPercent <= 5, "A spine item start is too far from its real page");
    require(std::fabs(before.total - 100) <= 15, "The total is too far from the real one");

    // Observations in reading order. The estimate of the pages that are not
    // read yet improves or holds, within half a page for each observation.
    auto map = mapOf(book, layout, model);
    double previous = std::fabs(map.total() - book.pages);
    for (int i = 0; i < book.items.size(); ++i) {
        map.observe(i, 0, 1, 1, book.real(i));
        const double now = std::fabs(map.total() - book.pages);
        require(now <= previous + 0.5 * (i + 1) + 1e-9 || now <= 1,
                "An observation made the total much worse");
        previous = qMin(previous, now);
    }
    require(std::fabs(map.total() - book.pages) < 1e-6,
            "With every spine item laid out, the total is the real one");
    for (int i = 0; i < book.items.size(); ++i)
        require(std::fabs(map.pagesBefore(i) - book.starts[i]) < 1e-6,
                "With every spine item laid out, each start is the real one");

    // The weights stay near the reference for a part that matches it.
    PageMap single;
    single.reset(book.bytes);
    single.setLayout(layout, 0);
    single.setMeasured(0, book.items[0]);
    const double start = single.total();
    single.observe(0, 0, 1, 1, qRound(single.itemPages(0)));
    require(std::fabs(single.total() - start) <= 1, "A matching observation must not move much");

    PageAnchor anchor;
    require(anchor.place(10, PageAnchor::Jump, false) == 10, "A jump shows the estimate");
    require(anchor.place(5, PageAnchor::Forward, false) == 11, "Forward adds one");
    require(anchor.place(5, PageAnchor::Forward, true) == 12,
            "A smaller estimate never moves the page back");
    require(anchor.place(20, PageAnchor::Forward, true) == 20,
            "A larger estimate moves the page up at a spine item start");
    require(anchor.place(30, PageAnchor::Forward, false) == 21,
            "Inside a spine item the page only adds one");
    require(anchor.place(30, PageAnchor::Same, false) == 21, "The same page keeps its number");
    require(anchor.place(3, PageAnchor::Backward, false) == 20, "Backward takes one away");
}

// Counted pages win over the guess from the bytes, before the background
// measurer reaches the spine item: a complete item counts with its real
// pages, an empty one with none, and a partly observed one with at least the
// pages observed in it.
void unmeasured(const PageEstimateLayout &layout)
{
    const QVector<qint64> bytes{ 1000, 4000, 200, 3000 };
    PageMap map;
    map.reset(bytes);
    map.setLayout(layout, 0);
    const auto equal = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    const auto consistent = [&] {
        double sum = 0;
        for (int i = 0; i < bytes.size(); ++i) {
            require(equal(map.pagesBefore(i), sum), "The start of an item is the sum before it");
            require(equal(map.pagesBefore(i, 10, 10), map.itemPages(i)),
                    "The end of an item is its pages");
            sum += map.itemPages(i);
        }
        require(equal(map.total(), sum), "The total is the sum of the items");
    };
    const int counted = 7;
    map.observe(3, 0, 30, 30, 6);
    map.observe(1, 0, 40, 40, counted);
    map.observe(2, 0, 2, 2, 0);
    require(map.nextUnmeasured() == 0, "No item may be measured");
    require(equal(map.itemPages(1), counted), "A complete item counts with its real pages");
    require(equal(map.itemPages(2), 0), "An empty item counts with no pages");
    require(equal(map.pagesBefore(1, 20, 40), counted / 2.0),
            "Inside a complete item, its real pages count");
    // The guess from the bytes uses the pages for one byte of the observed
    // parts. The total differs from it only by the observed items.
    const double perByte = (6.0 + counted) / (3000 + 4000 + 200);
    double guess = 0;
    for (const qint64 size : bytes)
        guess += qMax(1.0, size * perByte);
    const double difference = (6 - qMax(1.0, 3000 * perByte))
            + (counted - qMax(1.0, 4000 * perByte)) + (0 - qMax(1.0, 200 * perByte));
    std::printf("unmeasured: total %.2f, byte guess %.2f\n", map.total(), guess);
    require(equal(map.total() - guess, difference),
            "The total changes by the difference of the counted pages to the guess");
    consistent();

    // A partly observed item: the first half has more pages than the bytes
    // give for the whole item.
    map.observe(0, 0, 50, 100, 5);
    require(map.itemPages(0) >= 5, "A partly observed item keeps its observed pages");
    require(equal(map.pagesBefore(0, 50, 100), 5), "The observed part counts with its pages");
    consistent();
}

// A slice can start inside a part that was read before. The part splits there
// and no page is lost, also when another part follows it.
void overlappingParts(const PageEstimateLayout &layout)
{
    PageMap map;
    map.reset({ 1000, 1000 });
    map.setLayout(layout, 0);
    const auto equal = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    map.observe(0, 0, 60, 100, 12);
    require(map.observedRange(0, 30, 100).last == 60 && map.observedRange(0, 70, 100).last == 70,
            "The count must stop at a gap between parts");
    map.observe(0, 60, 100, 100, 9);
    map.observe(1, 0, 10, 10, 3);
    require(map.counted() && equal(map.total(), 24), "Every part must have its pages");
    const auto inside = map.observedRange(0, 30, 100);
    require(map.observedRange(0, 0, 100).last == 100 && map.observedRange(0, 60, 100).first == 60
                    && inside.first == 0 && inside.last == 100,
            "A search inside a counted part must keep the count through the next part");
    // The pages of a whole item: its part is one character of one.
    map.observe(1, 0, 1, 1, 3);
    require(map.observedRange(1, 0, 10).last == 0,
            "Pages of a whole item cover no text of a slice");
    require(map.partAcross(0, 0, 80) == 60 && map.partAcross(0, 0, 100) == -1
                    && map.partAcross(0, 60, 80) == -1,
            "Only a later part that goes on past the end lies across it");
    // The second place is in the second part: its pages count from the first.
    map.splitParts(0, 0, { { 25, 5 }, { 60, 12 }, { 75, 16 } });
    require(map.observations() == 5 && map.counted() && equal(map.total(), 24),
            "A split changed the pages of the spine item");
    require(equal(map.pagesBefore(0, 25, 100), 5) && equal(map.pagesBefore(0, 60, 100), 12)
                    && equal(map.pagesBefore(0, 75, 100), 16),
            "A split part starts at another page");
    // Impossible places, and places that no part reaches, change nothing.
    map.splitParts(0, 0, { { 50, 99 } });
    map.splitParts(0, 30, { { 50, 2 } });
    map.splitParts(1, 0, { { 40, 2 } });
    map.splitParts(1, 0, {});
    require(map.observations() == 5 && equal(map.total(), 24),
            "A split at an unknown place changed the parts");
}

// A measured chapter without content counts no pages before it has a layout.
// One that could not be read to its end keeps at least one page.
void emptyMeasured(const PageEstimateLayout &layout)
{
    const auto measured = [](const QByteArray &xhtml) {
        PageEstimateMeasurer measurer;
        measurer.feed(xhtml, true);
        return measurer.item();
    };
    PageMap map;
    map.reset({ 100, 100, 100, 100 });
    map.setMeasured(0, measured("<html><body><p>Text</p></body></html>"));
    map.setMeasured(1, measured("<html><body><p></p></body></html>"));
    map.setMeasured(2, measured("<html><body><img src=\"a.png\"/></body></html>"));
    map.setMeasured(3, measured("<html><body><p>"));
    for (const int slice : { 0, 6000 }) {
        map.setLayout(layout, slice);
        require(map.complete() && !map.counted(), "The pages must be an estimate");
        require(map.itemPages(1) == 0, "An empty chapter counts no pages in the estimate");
        require(map.itemPages(0) >= 1 && map.itemPages(2) >= 1 && map.itemPages(3) >= 1,
                "Text, an image or an unread chapter counts at least one page");
    }
}

// The saved record: a round trip keeps it, and records that are not valid
// are refused or lose only their invalid parts.
void record()
{
    PageEstimateRecord record;
    record.model = PageEstimateModel::reference();
    record.layout = "0123456789abcdef";
    record.spineItems = 40;
    record.item = 12;
    record.first = 6000;
    record.page = 3;
    record.partPages = 7;
    record.shown = 412;
    record.itemShown = 25;
    for (const int item : { 0, 1, 2, 5, 6, 30 })
        record.read.insert(item, item + 3);
    const auto json = record.toJson();
    require(json.value("read").toArray().size() == 3, "Read spine items are saved as runs");
    PageEstimateRecord loaded;
    require(PageEstimateRecord::fromJson(json, &loaded), "A saved record must load");
    require(loaded.layout == record.layout && loaded.spineItems == 40 && loaded.item == 12
                    && loaded.first == 6000 && loaded.page == 3 && loaded.partPages == 7
                    && loaded.shown == 412 && loaded.itemShown == 25 && loaded.read == record.read,
            "A round trip keeps the record");
    for (int i = 0; i < F::Count; ++i)
        require(std::fabs(loaded.model.weight[i] - record.model.weight[i]) < 1e-4,
                "A round trip keeps the weights");
    const auto size = QJsonDocument(json).toJson(QJsonDocument::Compact).size();
    require(size < 400, "A small record must stay small");

    const auto changed = [&json](const char *key, const QJsonValue &value) {
        auto copy = json;
        if (value.isUndefined())
            copy.remove(key);
        else
            copy[key] = value;
        return copy;
    };
    require(!PageEstimateRecord::fromJson(QJsonValue(), &loaded), "No record, nothing loads");
    require(!PageEstimateRecord::fromJson(changed("version", 2), &loaded),
            "An unknown version is refused");
    auto weights = json.value("weights").toArray();
    weights.removeLast();
    require(!PageEstimateRecord::fromJson(changed("weights", weights), &loaded),
            "Missing weights are refused");
    weights = json.value("weights").toArray();
    weights[0] = QString("1");
    require(!PageEstimateRecord::fromJson(changed("weights", weights), &loaded),
            "A weight that is not a number is refused");
    weights[0] = 5000;
    require(!PageEstimateRecord::fromJson(changed("weights", weights), &loaded),
            "A weight out of range is refused");

    // Invalid parts are left out; the weights still load.
    QJsonArray place;
    for (const int value : { 12, 6000, 7, 7 })
        place.append(value);
    require(PageEstimateRecord::fromJson(changed("place", place), &loaded) && loaded.item < 0
                    && loaded.read == record.read,
            "A page outside its part drops only the place");
    require(PageEstimateRecord::fromJson(changed("page", 0), &loaded) && loaded.item < 0,
            "A page below one drops the place");
    QJsonArray runs, run;
    run.append(4);
    run.append(9);
    run.append(-1);
    run.append(9);
    runs.append(run);
    runs.append(QString("run"));
    require(PageEstimateRecord::fromJson(changed("read", runs), &loaded) && loaded.read.size() == 1
                    && loaded.read.value(4) == 9,
            "A run stops at its first invalid page");

    // Too many read spine items: only the limit loads.
    QJsonArray long_run;
    long_run.append(0);
    for (int i = 0; i < PageEstimateRecord::maxRead + 100; ++i)
        long_run.append(10);
    QJsonArray long_runs;
    long_runs.append(long_run);
    require(PageEstimateRecord::fromJson(changed("read", long_runs), &loaded)
                    && loaded.read.size() == PageEstimateRecord::maxRead,
            "At most the limit of read spine items loads");

    // The map: parts without a gap make a complete spine item. Restored
    // pages count, but do not change the weights.
    PageMap map;
    map.reset({ 1000, 1000, 1000 });
    map.setLayout(Page().layout(), 100);
    map.observe(0, 0, 100, 250, 4);
    map.observe(0, 100, 200, 250, 4);
    map.observe(0, 200, 250, 250, 2);
    map.observe(1, 0, 100, 250, 4);
    map.observe(1, 200, 250, 250, 2);
    const auto complete = map.completeItems();
    require(complete.size() == 1 && complete.value(0) == 10,
            "Only a spine item without a gap is complete");
    PageMap restored;
    restored.reset({ 1000, 1000, 1000 });
    restored.setLayout(Page().layout(), 100);
    const auto before = restored.model();
    QMap<int, int> pages;
    pages.insert(1, 30);
    pages.insert(2, 0);
    pages.insert(7, 30);
    PageEstimateRecord empty = record;
    empty.read = pages;
    require(PageEstimateRecord::fromJson(empty.toJson(), &loaded) && loaded.read == pages,
            "A spine item without pages is saved and loads");
    restored.restore(pages);
    require(restored.observations() == 2, "A restored spine item outside the book is left out");
    require(restored.completeItems().value(1) == 30, "A restored spine item is complete");
    require(restored.completeItems().value(2, -1) == 0,
            "A restored spine item without pages is complete with none");
    for (int i = 0; i < F::Count; ++i)
        require(restored.model().weight[i] == before.weight[i],
                "Restored pages do not change the weights");
    // A layout of a part of a restored spine item does not make it
    // incomplete: the restored pages stay until every part has a layout.
    restored.restore({ { 0, 12 } });
    require(restored.counted(), "Every spine item has its pages");
    restored.observe(1, 0, 100, 250, 4);
    require(restored.counted() && restored.completeItems().value(1) == 30
                    && std::fabs(restored.itemPages(1) - 30) < 1e-9,
            "A layout of one part dropped the restored pages of its spine item");
    restored.restoreParts({ { 0, 0, 100, 250, 5 } });
    require(restored.counted() && restored.completeItems().value(0) == 12,
            "Restored parts dropped the restored pages of their spine item");
    restored.observe(1, 100, 250, 250, 25);
    require(restored.completeItems().value(1) == 29,
            "The parts of a spine item replace its restored pages once they cover it");
    restored.setLayout(PageEstimateLayout(), 0);
    require(!restored.counted(), "Another page forgets the restored pages");

    PageEstimateRecord whole = record;
    whole.wholeBook = true;
    require(PageEstimateRecord::fromJson(whole.toJson(), &loaded) && loaded.wholeBook,
            "A record of the whole book keeps its mark");
    require(PageEstimateRecord::fromJson(json, &loaded) && !loaded.wholeBook,
            "A record of chapter mode has no mark");
}

#if __has_include(<koblaze.h>)
// Reads the checked-in book forward in chapter mode, in small slices.
// Returns the rough page of each page.
QVector<Engine::RoughPages> readForward(const QByteArray &bytes, const Page &page, bool measure,
                                        int *slicePages)
{
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
    model.setChapterSlices(6);
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    require(model.go(0), "Cannot go to the first page");
    int steps = 0;
    while (measure && model.refinePageEstimate())
        ++steps;
    require(!measure || steps > 0, "Measuring must take steps");
    QVector<Engine::RoughPages> pages{ model.roughPages() };
    *slicePages = model.pages();
    while (model.turnInWindow(1)) {
        pages.append(model.roughPages());
        // The rough values do not change when asked again for the same page.
        const auto again = model.roughPages();
        require(again.page == pages.last().page && again.pages == pages.last().pages,
                "The same page must keep its rough values");
        *slicePages = qMax(*slicePages, model.pages());
    }
    require(!measure || !model.refinePageEstimate(), "Every spine item is measured at the end");
    return pages;
}

// Opens the checked-in book in chapter mode with `saved` state.
void openChapter(EngineDocument &model, const QByteArray &bytes, const QJsonObject &saved, int item)
{
    auto settings = saved;
    settings["koblaze_first_spine_item"] = item;
    settings["koblaze_last_spine_item"] = item;
    QString error;
    model.setChapterSlices(6);
    require(model.open(bytes, Page().viewport, settings, &error), qPrintable(error));
}

// A book that opens again shows the page number of the saved position, and
// keeps the corrected weights and the read spine items.
void reopen(const QByteArray &bytes)
{
    const Page page;
    EngineDocument first(test::readerFonts());
    QString error;
    require(first.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
    first.setChapterSlices(6);
    require(first.showSpineItems(0, 0, &error), qPrintable(error));
    require(first.go(0), "Cannot go to the first page");
    while (first.refinePageEstimate()) { }
    first.roughPages();
    for (int turn = 0; turn < 30; ++turn) {
        require(first.turnInWindow(1), "The fixture is too short to read on");
        first.roughPages();
    }
    const auto shown = first.roughPages();
    const auto saved = first.state();
    const auto record = saved.value("page_estimate").toObject();
    require(!record.isEmpty(), "Chapter mode saves a page estimate");
    require(record.value("page").toInt() == shown.page
                    && record.value("item_page").toInt() == shown.itemPage,
            "The record holds the page on the screen");
    require(!record.value("read").toArray().isEmpty(), "Read spine items are saved");
    const int item = first.spineItemOf(saved.value("position").toString());

    // The saved map supplies the numbers before the new measurement starts.
    EngineDocument second(test::readerFonts());
    openChapter(second, bytes, saved, item);
    const auto restored = second.roughPages();
    require(restored.page == shown.page && restored.pages == shown.pages && restored.pagesEstimated,
            "The saved estimate must be visible before measuring again");
    // A save before the measuring ends keeps the saved number and weights.
    PageEstimateRecord loaded;
    require(PageEstimateRecord::fromJson(second.state().value("page_estimate"), &loaded),
            "The book saves its record again");
    require(loaded.shown == shown.page, "The saved page number is kept while measuring");
    for (int i = 0; i < F::Count; ++i)
        require(std::fabs(loaded.model.weight[i] - record.value("weights").toArray()[i].toDouble())
                        < 1e-3,
                "The corrected weights carry over");
    while (second.refinePageEstimate()) { }
    const auto again = second.roughPages();
    std::printf("reopened: page %d of %d, saved page %d of %d\n", again.page, again.pages,
                shown.page, shown.pages);
    require(again.page == shown.page && again.itemPage == shown.itemPage,
            "The page number after opening again is the saved one");
    require(second.turnInWindow(1) && second.roughPages().page == shown.page + 1,
            "The next turn adds one");

    // Another font size: the numbers start from the estimate, with the
    // weights of the record.
    auto larger = saved;
    larger["font_pixels"] = page.font + 8;
    EngineDocument third(test::readerFonts());
    openChapter(third, bytes, larger, item);
    require(!third.roughPages().pages, "A new font size reused the old page estimate");
    while (third.refinePageEstimate()) { }
    require(third.roughPages().page >= 1, "Another layout still has a page number");
    require(!PageEstimateRecord::fromJson(third.state().value("page_estimate"), &loaded)
                    || loaded.layout != record.value("layout").toString(),
            "Another layout has another digest");

    // A damaged record is ignored.
    auto damaged = saved;
    damaged["page_estimate"] = QString("damaged");
    EngineDocument fourth(test::readerFonts());
    openChapter(fourth, bytes, damaged, item);
    require(!fourth.roughPages().pages, "A damaged record supplied a page count");
    while (fourth.refinePageEstimate()) { }
    require(fourth.roughPages().page >= 1, "A damaged record leaves the estimate");
}

// A book for the observations: dense text whose slices must be extended,
// four short spine items that make one unit, and a long last spine item.
test::BookFiles observedBook()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    const auto chapter = [](const QByteArray &body) {
        return "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title></head>"
               "<body>"
                + body + "</body></html>";
    };
    test::BookFiles files;
    QByteArray dense;
    for (int i = 0; i < 8; ++i)
        dense += "<p>" + sentence.repeated(70) + "</p>";
    files["dense.xhtml"] = chapter(dense);
    // Short spine items of different lengths: each has its own pages.
    const int lengths[] = { 1, 12, 4, 20 };
    for (int i = 0; i < 4; ++i) {
        QByteArray body = "<h1>Short " + QByteArray::number(i + 1) + "</h1>";
        for (int p = 0; p < lengths[i]; ++p)
            body += "<p>" + sentence.repeated(2) + "</p>";
        files[QString("short%1.xhtml").arg(i + 1)] = chapter(body);
    }
    QByteArray last;
    for (int i = 0; i < 120; ++i)
        last += "<p>" + sentence.repeated(3) + "</p>";
    files["last.xhtml"] = chapter(last);
    return test::publisherPackage(
            "en", "Observations", files,
            "<itemref idref=\"dense.xhtml\"/><itemref idref=\"short1.xhtml\"/>"
            "<itemref idref=\"short2.xhtml\"/><itemref idref=\"short3.xhtml\"/>"
            "<itemref idref=\"short4.xhtml\"/><itemref idref=\"last.xhtml\"/>");
}

// Opens the files of a book with `settings`, which can hold a saved state.
void openResources(EngineDocument &model, const test::BookFiles &files, const QJsonObject &settings,
                   QSize viewport = { 600, 800 })
{
    const auto sizes = kobalt::test::resourceSizes(files);
    auto source = kobalt::test::memoryResources(files);
    QString error;
    require(model.openResources(source, sizes, viewport, settings, &error), qPrintable(error));
}

// keepVerticalMargins: the fixture's paragraphs all have one length, so its
// page and slice boundaries depend on the page height. At some heights no page
// starts a paragraph, so a slice cannot end and grows to the whole spine item.
// Tests that expect every turn to show the next page number, or a later slice,
// keep the vertical margins at 24 (or the side margin if smaller). In keeping mode a
// spine item with fewer estimated than real pages repeats its last number.
QJsonObject pageSettings(bool keepVerticalMargins)
{
    QJsonObject settings{ { "font_pixels", 28 }, { "line_spacing_version", 1 } };
    if (keepVerticalMargins) {
        const int vertical = qMin(defaultMarginPixels(), readingPixels(24));
        settings["top_margin_pixels"] = vertical;
        settings["bottom_margin_pixels"] = vertical;
    }
    return settings;
}

void openFiles(EngineDocument &model, const test::BookFiles &files,
               bool keepVerticalMargins = false)
{
    openResources(model, files, pageSettings(keepVerticalMargins));
    model.setChapterSlices(6);
    QString error;
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    require(model.go(0), "Cannot go to the first page");
}

void splitTextEstimate()
{
    const QByteArray xhtml =
            "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>"
            "one <![CDATA[two]]><![CDATA[]]> thr&#101;e <em>f&#x6f;ur</em> five</p></body></html>";
    const QString plain = QStringLiteral("one two three four five");
    EngineDocument model(test::readerFonts());
    openResources(model,
                  test::publisherPackage("en", "Text positions", { { "part.xhtml", xhtml } },
                                         "<itemref idref='part.xhtml'/>"),
                  {});
    qint64 expectedWords = 0;
    for (const auto &word : plain.split(' ')) {
        const auto hits = model.searchPage(word, 0).hits;
        require(hits.size() == 1, qPrintable("Missing rendered word: " + word));
        const QString end = hits.first().end;
        const QString path = end.mid(end.lastIndexOf("/body"));
        qint64 words = -1;
        const auto fraction = pageEstimateTextFraction(xhtml, path, false, &words);
        const int length = plain.indexOf(word) + word.size();
        require(words == ++expectedWords, qPrintable("Incorrect word count at " + end));
        require(std::abs(fraction * plain.size() - length) < 0.000001,
                qPrintable(QString("Estimate at %1 (%2) counted %3 characters instead of %4")
                                   .arg(word, end)
                                   .arg(fraction * plain.size())
                                   .arg(length)));
    }
}

void selectionAcrossSliceAfterReflow()
{
    const auto files = test::engineBook(false, 1, 220);
    EngineDocument whole(test::readerFonts()), chapters(test::readerFonts());
    const QJsonObject large{ { "font_pixels", 32 }, { "line_spacing_version", 1 } };
    openResources(whole, files, large);
    chapters.setChapterSlices(25);
    openResources(chapters, files,
                  { { "font_pixels", 28 },
                    { "line_spacing_version", 1 },
                    { "koblaze_first_spine_item", 0 },
                    { "koblaze_last_spine_item", 0 } });
    require(chapters.applyAppearance(appearance::Patch(large), { 600, 800 }),
            "Cannot reflow selection fixture");
    while (chapters.page() + 1 < chapters.pages())
        require(chapters.turnInWindow(1), "Cannot reach the selection slice boundary");
    require(chapters.continuesAfter(), "Selection fixture has no following slice");
    require(whole.goTo(chapters.pageStart(chapters.page())), "Cannot locate the reference page");
    const auto expected = whole.annotationPageEdges();
    const auto actual = chapters.annotationPageEdges();
    require(expected.continuesAfter && actual.continuesAfter
                    && actual.first.text == expected.first.text
                    && actual.last.text == expected.last.text,
            "Reflow disabled selection across a slice boundary");
}

// An exclusive highlight end at the next page start belongs to the preceding page,
// including when that chapter's layout has left the window.
void offscreenRangeEnd()
{
    QByteArray body;
    for (int p = 0; p < 12; ++p)
        body += "<p style='page-break-before:always'>" + QByteArray("A word. ").repeated(28)
                + "End.</p>";
    const auto files =
            test::publisherPackage("en", "Range ends",
                                   { { "front.xhtml", test::publisherHtml("<p>Front.</p>") },
                                     { "text.xhtml", test::publisherHtml(body) } },
                                   "<itemref idref='front.xhtml'/><itemref idref='text.xhtml'/>");
    EngineDocument whole(test::readerFonts()), chapters(test::readerFonts());
    openResources(whole, files, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    openFiles(chapters, files);
    while (chapters.refinePageEstimate()) { }
    while (chapters.turnInWindow(1))
        chapters.roughPages();
    while (chapters.turnInWindow(-1)) { }
    require(Probe::windowLast(chapters) == 0, "The saved chapter must be off screen");
    require(whole.pages() > 2, "The saved chapter must span multiple pages");
    for (int p = 2; p < whole.pages(); ++p) {
        const QStringList range{ whole.pageStart(p - 1), whole.pageStart(p) };
        require(!range.first().isEmpty() && !range.last().isEmpty()
                        && range.first() != range.last(),
                "Adjacent pages must have distinct anchors");
        const auto expected = whole.bookPages(range, {}, true);
        require(expected == QVector<int>({ p, p }),
                "Whole-book range must end on the preceding page");
        const auto actual = chapters.bookPages(range, {}, true);
        require(actual.size() == 2 && actual.at(1) == p,
                "An offscreen highlight end included the next page");
    }
    for (int turn = 0; turn < 12; ++turn)
        require(chapters.turnInWindow(1), "Cannot reach a later chapter slice");
    require(chapters.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "Cannot prepare the reference page count");
    const QStringList ends{ whole.pageStart(1), "/body/DocFragment[2].0",
                            "/body/DocFragment[2]/body/p[1]/text().0" };
    for (const auto &end : ends) {
        const QStringList range{ whole.pageStart(0), end };
        require(chapters.bookPages(range, {}, true) == whole.bookPages(range, {}, true),
                "An exclusive chapter-start end included that chapter from a later slice");
    }
}

// A spine item without text between two chapters: the forward turn past it
// adds one page, also when the number shown is ahead of the estimate. The
// second chapter is short, so that it shares a unit with the empty item, or
// long, so that the empty item is alone.
void emptyItem()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    const auto chapter = [](const QByteArray &body) {
        return "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title></head>"
               "<body>"
                + body + "</body></html>";
    };
    const auto paragraphs = [&](int count) {
        QByteArray body = "<h1>Chapter</h1>";
        for (int p = 0; p < count; ++p)
            body += "<p>" + sentence.repeated(3) + "</p>";
        return body;
    };
    for (const int second : { 6, 80 }) {
        test::BookFiles files;
        files["one.xhtml"] = chapter(paragraphs(40));
        files["empty.xhtml"] = chapter("");
        files["two.xhtml"] = chapter(paragraphs(second));
        files = test::publisherPackage(
                "en", "Empty", files,
                "<itemref idref=\"one.xhtml\"/><itemref idref=\"empty.xhtml\"/>"
                "<itemref idref=\"two.xhtml\"/>");
        EngineDocument first(test::readerFonts());
        openFiles(first, files);
        while (first.refinePageEstimate()) { }
        first.roughPages();
        auto saved = first.state();
        auto record = saved.value("page_estimate").toObject();
        require(!record.isEmpty(), "Chapter mode saves a page estimate");
        saved["koblaze_first_spine_item"] = 0;
        saved["koblaze_last_spine_item"] = 0;

        EngineDocument model(test::readerFonts());
        model.setChapterSlices(6);
        openResources(model, files, saved);
        require(model.roughPages().page == record.value("page").toInt(),
                "An empty spine item must not delay the saved page number");
        while (model.refinePageEstimate()) { }
        auto rough = model.roughPages();
        require(rough.page == record.value("page").toInt(), "The saved page number comes back");
        QVector<int> items{ model.spineItemOf(model.position()) };
        while (model.turnInWindow(1)) {
            const auto next = model.roughPages();
            items.append(model.spineItemOf(model.position()));
            // The estimate never goes back. The numbers move once, to the
            // real pages.
            require(next.page >= rough.page || (rough.pagesEstimated && !next.pagesEstimated),
                    qPrintable(QString("Page %1 followed page %2 in spine item %3")
                                       .arg(next.page)
                                       .arg(rough.page)
                                       .arg(items.last())));
            rough = next;
        }
        require(rough.page == items.size() && rough.pages == items.size(),
                "A book read as a whole ends on its real last page");
        std::printf("empty spine item, second chapter of %d paragraphs: %lld pages, last %d\n",
                    second, qlonglong(items.size()), rough.page);
        require(items.first() == 0 && items.last() == 2, "The book was not read to its end");
        require(!items.contains(1), "The empty spine item has no page");
        // Every spine item had a layout, the empty one too.
        require(Probe::map(model).completeItems().value(1, -1) == 0,
                "The empty spine item is complete with no pages");
        require(!rough.pagesEstimated, "The total of a book read as a whole is not estimated");
    }
}

// The book starts with spine items without pages. A turn back from the first
// page after them has nowhere to go: it must not show a later page.
void emptyFirstItems()
{
    const auto chapter = [](const QByteArray &body) {
        return "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title></head>"
               "<body>"
                + body + "</body></html>";
    };
    const QByteArray text = "<p>"
            + QByteArray("The reader turns the page and the text goes on. ").repeated(6) + "</p>";
    test::BookFiles files;
    files["none.xhtml"] = chapter("");
    files["blank.xhtml"] = chapter("<div style=\"display: none\">Not shown</div>");
    files["one.xhtml"] = chapter(text.repeated(120));
    files["two.xhtml"] = chapter(text.repeated(120));
    files = test::publisherPackage("en", "Empty start", files,
                                   "<itemref idref=\"none.xhtml\"/><itemref idref=\"blank.xhtml\"/>"
                                   "<itemref idref=\"one.xhtml\"/><itemref idref=\"two.xhtml\"/>");
    for (const int slicePages : { 6, 1000 }) {
        EngineDocument model(test::readerFonts());
        model.setChapterSlices(slicePages);
        openResources(model, files, {});
        QString error;
        require(model.showSpineItems(2, 2, &error), qPrintable(error));
        const auto start = model.position();
        const auto page = model.image(model.page());
        const auto same = [&](const char *message) {
            require(model.position() == start && model.image(model.page()) == page, message);
        };
        require(model.previewTurn(-1, {}, {}).image.isNull(),
                "The preview before the first page shows a page");
        same("A preview moved the page");
        require(!model.turnInWindow(-1), "A turn back found a page before the first one");
        same("A turn back from the first page moved");
        require(model.turnInWindow(1) && model.turnInWindow(-1), "The book must still turn");
        same("Turning on and back did not return to the first page");
    }
}

void exactPagesAfterAppearanceChange()
{
    const auto files = test::engineBook(false, 1, 220);
    EngineDocument chapter(test::readerFonts()), reference(test::readerFonts());
    openFiles(chapter, files);
    require(chapter.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "Cannot prepare the first layout");
    const int original = chapter.roughPages().pages;
    const QJsonObject larger{ { "font_pixels", 48 }, { "line_spacing_version", 1 } };
    require(chapter.applyAppearance(appearance::Patch(larger)), "Cannot enlarge the text");
    openResources(reference, files, larger);
    require(reference.pages() != original, "Font change must alter pagination");
    const auto before = chapter.roughPages();
    require(before.pages == 0 || before.pagesEstimated || before.pages == reference.pages(),
            "A stale whole-book layout supplied an exact count after reflow");
    require(chapter.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "Cannot prepare the second layout");
    const auto after = chapter.roughPages();
    require(!after.pagesEstimated && after.pages == reference.pages(),
            "The new layout must supply the exact total");
}

void normalizedSearchRanges()
{
    const auto files = test::publisherPackage(
            "en", "Search", { { "one.xhtml", test::publisherHtml("<p>ﬀ q&#x315;&#x300;</p>") } },
            "<itemref idref='one.xhtml'/>");
    EngineDocument model(test::readerFonts());
    openResources(model, files, {});
    const auto match = [&](const QString &query, const QString &source) {
        SearchBatch batch;
        QVector<SearchHit> hits;
        for (int i = 0; !batch.done && i < 100; ++i) {
            batch = model.searchText(query, batch.cursor, 1);
            hits += batch.hits;
        }
        require(batch.done && hits.size() == 1 && hits.first().text == source
                        && hits.first().start != hits.first().end,
                "A normalized match must return its original source text once across batches");
    };
    match("f", "ﬀ");
    match(QStringLiteral("q\u0300\u0315"), QStringLiteral("q\u0315\u0300"));
    match(QStringLiteral("\u0300\u0315"), QStringLiteral("\u0315\u0300"));
}

// A long spine item has a layout for one part at a time. A search of the
// book must find the matches in every part, as in the whole book.
void searchLongItem()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    QByteArray body;
    for (int i = 0; i < 400; ++i)
        body += "<p>" + sentence.repeated(3) + (i % 37 == 5 ? "A quagmire here. " : "") + "</p>";
    test::BookFiles files;
    files["long.xhtml"] = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title>"
                          "</head><body>"
            + body + "</body></html>";
    files["after.xhtml"] = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>After"
                           "</title></head><body><p>One more quagmire.</p></body></html>";
    files = test::publisherPackage(
            "en", "Long", files, "<itemref idref=\"long.xhtml\"/><itemref idref=\"after.xhtml\"/>");
    const auto hits = [](EngineDocument &model) {
        QStringList starts;
        SearchCursor cursor;
        for (int round = 0; round < 100000; ++round) {
            const auto batch = model.searchText("quagmire", cursor, 100);
            for (const auto &hit : batch.hits)
                starts.append(hit.start);
            cursor = batch.cursor;
            if (batch.done)
                return starts;
        }
        require(false, "The search must end");
        return starts;
    };
    EngineDocument whole(test::readerFonts());
    openResources(whole, files, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    const auto expected = hits(whole);
    require(expected.size() == 12, "The fixture has twelve matches");
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    const auto shown = model.pageStart(model.page());
    const auto found = hits(model);
    require(found == expected, "Chapter mode must find the matches of the whole book");
    require(model.pageStart(model.page()) == shown, "The search must not move the page on screen");
    // The list asks for the text around each hit later. A hit in a part
    // that has no layout at that moment gets the same text as in the whole book.
    const auto details = [&](EngineDocument &document) {
        QVector<SearchHit> wanted;
        for (const auto &start : expected)
            wanted.append({ start, start, {}, {}, {} });
        QStringList texts;
        for (const auto &hit : document.searchDetails(wanted, SearchScope::Book, {}))
            texts.append(hit.start + " | " + hit.before + " | " + hit.after);
        return texts;
    };
    const auto wholeDetails = details(whole), chapterDetails = details(model);
    require(wholeDetails.size() == expected.size() && !wholeDetails.first().contains("|  |"),
            "The whole book must give the text around each hit");
    require(chapterDetails == wholeDetails,
            "Chapter mode must give the text around a hit as the whole book does");
    require(model.pageStart(model.page()) == shown,
            "The text around the hits must not move the page on screen");
}

// Chapter mode rules out the spine items that cannot hold a query before it
// loads them. A word that markup or hidden text splits stays findable, as in
// the whole book. So does a letter whose combining marks markup splits: the
// search puts the marks in canonical order across the inline element.
void searchSplitWords()
{
    // Each spine item is long enough to be a unit of its own, so that the
    // search must decide whether to load it.
    const QByteArray filler = "<p>"
            + QByteArray("The reader turns the page and the text goes on without a break. ")
                      .repeated(3)
            + "</p>";
    const auto page = [&](const QByteArray &head, const QByteArray &body) {
        return "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title>" + head
                + "</head><body>" + filler.repeated(300) + body + "</body></html>";
    };
    test::BookFiles files;
    files["start.xhtml"] = page({}, "<p>Nothing to find here.</p>");
    files["markup.xhtml"] = page({}, "<p>The ze<i>bra</i> runs.</p>");
    files["hidden.xhtml"] = page("<style>.gone{display:none}</style>",
                                 "<p>A ze<span class=\"gone\">qq</span>bra hides.</p>");
    files["apart.xhtml"] = page({}, "<p>Zest and bravery, all apart.</p>");
    files["across.xhtml"] = page({}, "<p>The <b>z</b><i>e</i>bra<span>s</span> run.</p>");
    files["marks.xhtml"] = page({}, "<p>a&#x301;<span>&#x323;</span>b</p>");
    files = test::publisherPackage(
            "en", "Split", files,
            "<itemref idref=\"start.xhtml\"/><itemref idref=\"markup.xhtml\"/>"
            "<itemref idref=\"hidden.xhtml\"/><itemref idref=\"apart.xhtml\"/>"
            "<itemref idref=\"across.xhtml\"/><itemref idref=\"marks.xhtml\"/>");
    const auto hits = [](EngineDocument &model, const QString &query) {
        QStringList starts;
        SearchCursor cursor;
        for (int round = 0; round < 100000; ++round) {
            const auto batch = model.searchText(query, cursor, 100);
            for (const auto &hit : batch.hits)
                starts.append(hit.start);
            cursor = batch.cursor;
            if (batch.done)
                return starts;
        }
        require(false, "The search must end");
        return starts;
    };
    EngineDocument whole(test::readerFonts());
    openResources(whole, files, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    // A with a dot below and an acute accent, then b.
    const auto marked = QString::fromUtf8("\u1ea1\u0301b");
    for (const auto &query :
         { QStringLiteral("zebra"), QStringLiteral("zebras"), QStringLiteral("bravery"),
           QStringLiteral("zest"), QStringLiteral("nothing"), marked }) {
        const auto expected = hits(whole, query);
        require(hits(model, query) == expected,
                qPrintable(QString("Chapter mode must find \"%1\" as the whole book does")
                                   .arg(query)));
        if (query == QLatin1String("zebra"))
            require(expected.size() >= 3, "The fixture splits the word three times");
        if (query == marked)
            require(expected.size() == 1, "The fixture holds the marked letter once");
    }
}

// In a long spine item, a forward step to the first page of a slice that is
// not the next one shows the estimate there, not one more than the last
// page. Steps to the next slice never go down.
void laterSlice()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    QByteArray body;
    for (int i = 0; i < 400; ++i)
        body += "<p>" + sentence.repeated(3) + "</p>";
    test::BookFiles files;
    files["long.xhtml"] = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title>"
                          "</head><body>"
            + body + "</body></html>";
    files = test::publisherPackage("en", "Long", files, "<itemref idref=\"long.xhtml\"/>");
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    while (model.refinePageEstimate()) { }
    auto rough = model.roughPages();
    const auto forward = [&] {
        require(model.turnInWindow(1), "The fixture is too short to read on");
        const auto next = model.roughPages();
        require(next.page > rough.page && next.itemPage > rough.itemPage,
                "The page number went back on a forward turn");
        rough = next;
    };
    // Into the second slice, and to its last page.
    while (Probe::sliceFirst(model) == 0)
        forward();
    while (model.page() + 1 < Probe::visiblePages(model))
        forward();
    const int target = Probe::sliceFirst(model) + 10 * Probe::sliceSize(model);
    require(target < Probe::spineItemText(model), "The spine item is too short");
    require(Probe::layoutSlice(model, target) && model.go(0), "Cannot lay out a later slice");
    const auto far = model.roughPages();
    const auto &map = Probe::map(model);
    const double inItem =
            map.pagesBefore(0, Probe::sliceFirst(model), qMax(1, Probe::spineItemText(model)));
    const int estimate = qRound(map.pagesBefore(0) + inItem) + 1;
    std::printf("later slice: page %d after page %d, estimate %d\n", far.page, rough.page,
                estimate);
    require(estimate > rough.page + 10, "The later slice is too close");
    require(far.page == estimate && far.itemPage == qRound(inItem) + 1,
            "A step to a later slice shows the estimate");
    rough = far;
    while (model.turnInWindow(1)) {
        const auto next = model.roughPages();
        // The estimate never goes back. The numbers move once, to the real
        // pages.
        require(next.page >= rough.page || (rough.pagesEstimated && !next.pagesEstimated),
                "The page number went back on a forward turn");
        rough = next;
    }
}

// A change of settings that does not move the pages keeps the observed
// pages and the shown number. One that moves them forgets the observations.
void keptObservations()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, observedBook());
    // Into the unit of short spine items, which gives one observation each.
    while (Probe::map(model).observations() < 3) {
        require(model.turnInWindow(1), "The fixture is too short to read on");
        model.roughPages();
    }
    const int observed = Probe::map(model).observations();
    const int shown = model.roughPages().page;
    model.setDarkMode(true);
    require(Probe::map(model).observations() == observed && model.roughPages().page == shown,
            "Dark mode forgot the observed pages");
    require(model.applyAppearance(
                    appearance::Patch(qt::object({ { "normalize_text_colors", true } }))),
            "Cannot normalize the text colors");
    require(Probe::map(model).observations() >= observed && model.roughPages().page == shown,
            "The text colors forgot the observed pages");
    require(model.applyAppearance(appearance::Patch(qt::object({ { "font_pixels", 32 } }))),
            "Cannot change the font size");
    require(Probe::map(model).observations() < observed,
            "Another font size kept the observed pages");
}

// A slice that ends at a given place shows all its pages. A jump from one of
// them to the slice after it is not a step to the same page.
void jumpPastForcedEnd()
{
    QByteArray body;
    for (int i = 0; i < 300; ++i)
        body += "<p>The reader turns the page and the text goes on without a break in it.</p>";
    test::BookFiles files;
    files["text.xhtml"] = test::publisherHtml(body);
    files = test::publisherPackage("en", "Slices", files, "<itemref idref=\"text.xhtml\"/>");
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    while (model.refinePageEstimate()) { }
    while (Probe::sliceFirst(model) == 0 || model.page() < 1) {
        require(model.turnInWindow(1), "The fixture is too short to read on");
        model.roughPages();
    }
    const auto later = model.pageStart(1);
    const int start = Probe::sliceFirst(model);
    require(model.go(0), "Cannot go to the start of the slice");
    Probe::forgetSliceStarts(model);
    require(model.turnInWindow(-1) && Probe::sliceEnd(model) == start
                    && Probe::visiblePages(model) == 0 && model.pages() > 2,
            "The slice before does not end where the next one starts");
    require(model.go(1), "Cannot go back in the slice");
    const int shown = model.roughPages().page;
    require(model.goTo(later) && Probe::sliceFirst(model) == start && model.page() == 1,
            "Cannot jump to the next slice");
    require(shown > 0 && model.roughPages().page > shown,
            "A jump to a later slice kept the page number");
}

// The details of an early result move the layout that a search uses. The search
// goes back to its own slice, and does not lay out the text up to there again.
void searchAfterEarlyDetails()
{
    QByteArray body;
    for (int i = 0; i < 1200; ++i)
        body += "<p>The reader turns the page and the text goes on without a break in it.</p>";
    test::BookFiles files;
    files["text.xhtml"] = test::publisherHtml(body);
    files = test::publisherPackage("en", "Search", files, "<itemref idref=\"text.xhtml\"/>");
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    const int limit = 4 * Probe::sliceSize(model);
    require(Probe::spineItemText(model) > 3 * limit, "The chapter is too short");
    QVector<SearchHit> hits;
    SearchBatch batch;
    int longest = 0;
    do {
        batch = model.searchText("reader", batch.cursor, 40, SearchScope::Book, {}, false);
        longest = qMax(longest, Probe::searchedSlice(model));
        hits += batch.hits;
        // An early result that is not in the slice on screen.
        if (!batch.done && !batch.hits.isEmpty())
            model.searchDetails(hits.mid(hits.size() / 4, 1), SearchScope::Book, {});
    } while (!batch.done && hits.size() <= 1200);
    require(hits.size() == 1200, "The search repeated or skipped a result");
    require(longest > 0 && longest <= limit, "The search laid out the text before its place again");
}

// The long layout counts the whole chapter. A search that stops while
// entering its third slice resumes inside one of the counted parts.
void searchKeepsCountedPages()
{
    const auto paragraph =
            "<p style='page-break-before:always'>reader " + QByteArray(93, 'x') + "</p>";
    const auto files = test::publisherPackage(
            "en", "Search", { { "text.xhtml", test::publisherHtml(paragraph.repeated(100)) } },
            "<itemref idref='text.xhtml'/>");
    EngineDocument model(test::readerFonts());
    openResources(model, files, pageSettings(true), { 420, 560 });
    model.setChapterSlices(4);
    require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the first slice");
    const int third = 2 * Probe::sliceEnd(model);
    require(model.goToFraction(1), "Cannot reach the end of the chapter");
    while (model.refinePageEstimate()) { }
    const auto before = model.roughPages();
    require(!before.pagesEstimated && before.pages == 100, "The chapter must be counted");
    bool stopped = false;
    SearchBatch batch;
    int hits = 0;
    for (int call = 0; !batch.done && call < 100; ++call) {
        const auto current = [&] {
            stopped = stopped || Probe::searchStart(model) >= third;
            return !stopped;
        };
        if (stopped)
            batch = model.searchText("reader", batch.cursor, 20, SearchScope::Book, {}, false);
        else
            batch = model.searchText("reader", batch.cursor, 20, SearchScope::Book, {}, false,
                                     current);
        hits += batch.hits.size();
    }
    require(stopped && batch.done && hits == 100, "Search must stop and resume in the chapter");
    const auto after = model.roughPages();
    require(!after.pagesEstimated && after.page == before.page && after.pages == before.pages,
            "Resuming a search lost the exact page count");

    // If the counted part ends inside a page, the slice can replace the
    // part only when it also covers the beginning.
    const int text = Probe::spineItemText(model);
    auto &map = Probe::editMap(model);
    for (const int start : { 0, third }) {
        map.observe(0, 0, text, text, 100);
        map.observe(0, start, third + 1, text, 1);
        require(Probe::layoutSlice(model, third), "Cannot lay out the third slice");
        const auto range = map.observedRange(0, third, text);
        require(range.first == start && range.last == (start ? Probe::sliceEnd(model) : third + 1),
                "A slice must keep the counted prefix or replace the entire part");
    }

    // A counted part can also start inside a page and end beyond this slice.
    map.observe(0, 0, text, text, 100);
    map.observe(0, third + 1, text, text, 60);
    require(Probe::layoutSlice(model, third), "Cannot lay out the overlapping slice");
    const auto tail = map.observedRange(0, third + 1, text);
    require(tail.first == third + 1 && tail.last == text,
            "A slice dropped the counted pages beyond its end");
}

// The direction of a turn does not count for the next book.
void reopenAfterTurnBack()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, observedBook());
    require(model.turnInWindow(1) && model.turnInWindow(-1), "Cannot turn back");
    require(Probe::lastTurn(model) < 0, "The turn back has no direction");
    openResources(model, observedBook(), pageSettings(false));
    require(Probe::lastTurn(model) == 0, "The last turn still counts in another book");
}

// Each layout gives the page estimate its real pages: a slice with the
// characters it really holds, also when it was extended, and each spine
// item of a unit with its own pages. A stopped layout gives none. The page
// number never goes back while the reader turns forward, also into a spine
// item that was opened ahead.
void observations()
{
    const auto files = observedBook();
    EngineDocument model(test::readerFonts());
    openFiles(model, files);
    while (model.refinePageEstimate()) { }
    const int slice = Probe::sliceSize(model);
    QMap<int, int> turned;
    int extended = 0, units = 0, crossings = 0, adopted = 0, stops = 0;
    auto rough = model.roughPages();
    require(rough.page == 1, "The book starts on page one");
    for (int turn = 0;; ++turn) {
        const int item = model.spineItemOf(model.position());
        ++turned[item];
        if (Probe::windowFirst(model) == 0
            && Probe::sliceEnd(model) - Probe::sliceFirst(model) > slice)
            ++extended;
        if (Probe::windowLast(model) > Probe::windowFirst(model))
            ++units;
        // Work ahead that stops before it ends adds no observation.
        const int observed = Probe::map(model).observations();
        const int first = Probe::sliceFirst(model), window = Probe::windowFirst(model);
        const int end = Probe::sliceEnd(model);
        const auto *ahead = Probe::ahead(model);
        int checks = 0;
        bool asked = false;
        const int limit = (turn * 7) % 45;
        model.prepareAhead([&] {
            asked = asked || ++checks > limit;
            return !asked;
        });
        if (asked && Probe::sliceFirst(model) == first && Probe::sliceEnd(model) == end
            && Probe::windowFirst(model) == window && Probe::ahead(model) == ahead) {
            ++stops;
            require(Probe::map(model).observations() == observed,
                    "A stopped layout gave an observation");
        }
        // The reader prepares the work ahead completely in most idle times.
        if (turn % 2)
            model.prepareAhead();
        const auto *prepared = Probe::ahead(model);
        const auto *preparedView = prepared ? Probe::view(*prepared) : nullptr;
        const int before = Probe::windowFirst(model);
        if (!model.turnInWindow(1))
            break;
        if (prepared && Probe::windowFirst(model) != before) {
            ++crossings;
            adopted += Probe::view(model) == preparedView;
        }
        const auto next = model.roughPages();
        // An estimate can repeat a number at the end of a spine item. The
        // numbers move once, when the book has its real pages.
        require(next.page >= rough.page || (rough.pagesEstimated && !next.pagesEstimated),
                "The page number went back on a forward turn");
        rough = next;
    }
    std::printf("observations: %d pages in extended slices, %d pages in a unit, %d of %d "
                "spine items shown from ahead, %d stops\n",
                extended, units, adopted, crossings, stops);
    require(extended > 0, "The dense spine item needs extended slices");
    require(units > 0, "The short spine items must make one unit");
    require(adopted > 0 && adopted == crossings, "A spine item opened ahead must be shown");
    require(stops > 5, "The work ahead was not stopped");
    // Every spine item was read as a whole: its real pages are the pages
    // that were turned in it, each item of the unit with its own.
    const auto complete = Probe::map(model).completeItems();
    for (auto it = turned.cbegin(); it != turned.cend(); ++it)
        require(complete.value(it.key(), -1) == it.value(),
                qPrintable(QString("Spine item %1 observed %2 pages, %3 were turned")
                                   .arg(it.key())
                                   .arg(complete.value(it.key(), -1))
                                   .arg(it.value())));
    require(turned.size() == 6, "Every spine item has pages");
    require(turned.value(1) < turned.value(4), "The short spine items have their own pages");

    // The idle work measures after it prepares the next unit. The work ahead
    // in the next idle time keeps the document it opened.
    EngineDocument fresh(test::readerFonts());
    openFiles(fresh, files);
    QString error;
    require(fresh.showSpineItems(1, 4, &error) && fresh.go(0), qPrintable(error));
    fresh.roughPages();
    fresh.prepareAhead();
    const auto *opened = Probe::ahead(fresh);
    require(opened, "The last unit before a spine item opens it ahead");
    require(fresh.refinePageEstimate(), "The book is not measured yet");
    while (fresh.refinePageEstimate()) { }
    fresh.roughPages();
    fresh.prepareAhead();
    require(Probe::ahead(fresh) == opened,
            "Measuring made the work ahead open the next unit again");
}

// A book for the rough page numbers: a cover without text, a long chapter in
// several slices, a picture without text between chapters, another long
// chapter and two short ones that make one unit.
test::BookFiles pagesBook()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    const auto chapter = [](const QByteArray &body) {
        return "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title></head>"
               "<body>"
                + body + "</body></html>";
    };
    const auto paragraphs = [&](int count) {
        QByteArray body = "<h1>Chapter</h1>";
        for (int p = 0; p < count; ++p)
            body += "<p>" + sentence.repeated(3) + "</p>";
        return body;
    };
    const QByteArray picture = "<div><svg xmlns=\"http://www.w3.org/2000/svg\" width=\"300\" "
                               "height=\"400\" viewBox=\"0 0 300 400\"><rect width=\"300\" "
                               "height=\"400\" fill=\"#888888\"/></svg></div>";
    test::BookFiles files;
    files["cover.xhtml"] = chapter(picture);
    files["long.xhtml"] = chapter(paragraphs(150));
    files["plate.xhtml"] = chapter(picture);
    files["middle.xhtml"] = chapter(paragraphs(120));
    files["short1.xhtml"] = chapter(paragraphs(4));
    files["short2.xhtml"] = chapter(paragraphs(6));
    return test::publisherPackage(
            "en", "Pages", files,
            "<itemref idref=\"cover.xhtml\"/><itemref idref=\"long.xhtml\"/>"
            "<itemref idref=\"plate.xhtml\"/><itemref idref=\"middle.xhtml\"/>"
            "<itemref idref=\"short1.xhtml\"/><itemref idref=\"short2.xhtml\"/>");
}

// Resolving a saved place can replace the initial chapter while its opening
// callback is still active. Retained chapters must not keep that stack pointer.
void savedPlaceOutsideOpeningWindow()
{
    const auto files = pagesBook();
    const QJsonObject settings{ { "font_pixels", 28 }, { "line_spacing_version", 1 } };
    EngineDocument whole(test::readerFonts());
    openResources(whole, files, settings);
    const auto chapter = whole.chapters().last();
    require(whole.goTo(chapter.position), "Cannot select a later chapter");
    const auto place = whole.position();
    auto saved = settings;
    saved["position"] = place;
    saved["koblaze_first_spine_item"] = 0;
    saved["koblaze_last_spine_item"] = 0;
    EngineDocument model(test::readerFonts());
    model.setChapterSlices(1);
    openResources(model, files, saved);
    require(model.position() == place, "Opening must resolve a place outside its initial window");
    require(ReaderLocationProbe::callbacksDetached(model),
            "Opening left a dead callback on a retained chapter");
    // A further jump moves the initial view from the ahead slot into the
    // retained cache. Building the whole book clears that cache.
    require(model.goTo(whole.chapters().at(2).position), "Cannot jump to another chapter");
    const auto shown = model.position();
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "Cannot build the whole book after retaining a chapter");
    require(ReaderLocationProbe::callbacksDetached(model),
            "Background pagination retained an opening callback");
    require(model.setChapterMode(false, appearance::Patch(settings), { 600, 800 }),
            "Cannot replace retained chapters with the whole book");
    require(model.position() == shown, "The whole-book handoff changed the reading position");
    // Hybrid appearance edits return to chapter mode before changing text.
    // Repeat the edit and whole-book handoff away from the cover.
    const auto minimum = minimumFontPixels();
    const appearance::Patch tooSmall(qt::object({ { "font_pixels", minimum - 1 } }));
    require(!model.setChapterMode(true, tooSmall, { 600, 800 }) && !model.partOfBook()
                    && model.position() == shown,
            "An invalid font size replaced the whole book");
    for (const int pixels : { 36, minimum, 28 }) {
        const appearance::Patch next(qt::object({ { "font_pixels", pixels } }));
        require(model.setChapterMode(true, next, { 600, 800 }),
                "Cannot change text size in chapter mode");
        require(model.position() == shown, "A Hybrid font change returned to another position");
        require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Cannot rebuild the whole book after a font change");
        require(model.setChapterMode(false, next, { 600, 800 }) && model.position() == shown,
                "The handoff after a font change moved the reading position");
        require(Probe::callbacksDetached(model), "A font change retained a callback");
    }
}

// Reflow and saved-position resolution open nested slice layouts. A caller
// that was interrupted must not wait for those layouts to finish.
void nestedSliceHonorsCancellation()
{
    // The opening paragraph needs an extension. Forced breaks later in the chapter
    // give the layout whole pages on which to end that slice.
    QByteArray body = "<p>" + QByteArray("The reader turns the page. ").repeated(600) + "</p>";
    for (int i = 0; i < 40; ++i)
        body += "<p style='page-break-before:always'>Page " + QByteArray::number(i) + ". "
                + QByteArray("The chapter continues. ").repeated(30) + "</p>";
    test::BookFiles files;
    files["text.xhtml"] = test::publisherHtml(body);
    files = test::publisherPackage("en", "Reflow", files, "<itemref idref=\"text.xhtml\"/>");
    EngineDocument model(test::readerFonts()), reference(test::readerFonts());
    openFiles(model, files);
    openFiles(reference, files);
    const auto compare = [&] {
        require(Probe::sliceFirst(model) == Probe::sliceFirst(reference)
                        && Probe::sliceEnd(model) == Probe::sliceEnd(reference)
                        && Probe::visiblePages(model) == Probe::visiblePages(reference)
                        && model.pages() == reference.pages() && model.page() == reference.page(),
                "Resumed layout differs from the uninterrupted slice or page");
        const auto start = reference.pageStart(reference.page());
        require(!start.isEmpty() && model.pageStart(model.page()) == start
                        && model.position() == reference.position(),
                "Resumed layout changed the page start or reading position");
        const auto expected = reference.image(reference.page());
        require(!expected.isNull() && model.image(model.page()) == expected,
                "Resumed layout painted a different page");
    };
    const auto turn = [&](int direction) {
        require(reference.turnInWindow(direction) && model.turnInWindow(direction),
                "Cannot turn to the comparison page");
        compare();
    };
    const auto interrupt = [&](bool duringExtension) {
        require(!Probe::layoutSliceWithCancelledCaller(model, duringExtension)
                        && model.layoutInterrupted(),
                duringExtension ? "A nested slice failed to stop during extension"
                                : "A nested slice ignored its caller's cancellation");
        require(model.resumeLayout() && !model.layoutInterrupted(),
                "A cancelled nested slice failed to resume");
        require(Probe::callbacksDetached(model), "The interrupted slice retained a callback");
        compare();
    };
    interrupt(false);
    turn(1);
    interrupt(true);
    turn(-1);

    // Inside the opening paragraph the layout can grow from page one.
    // Reach a real block boundary before testing the next independent slice.
    while (Probe::visiblePages(reference) == reference.pages()) {
        const int shown = reference.pages();
        require(reference.go(shown - 1) && model.go(shown - 1), "Cannot reach the growing edge");
        reference.prepareAhead();
        model.prepareAhead();
        require(reference.pages() > shown, "Preparing the long paragraph did not advance");
        compare();
    }
    const int boundary = Probe::sliceEnd(reference);
    require(boundary > 0 && boundary < Probe::spineItemText(reference),
            "The fixture must have a second slice");
    const int lookAhead = Probe::visiblePages(reference);
    require(lookAhead > 0 && reference.go(lookAhead) && model.go(lookAhead),
            "The fixture must have a page laid out beyond the cut");
    const int observations = Probe::map(model).observations();
    bool stopped = false;
    model.prepareAhead([&] {
        stopped = stopped || Probe::sliceFirst(model) == boundary;
        return !stopped;
    });
    require(stopped && !model.layoutInterrupted() && Probe::callbacksDetached(model),
            "Preparing the next slice must stop and restore a usable layout");
    require(Probe::map(model).observations() == observations,
            "A cancelled predictive layout recorded an observation");
    compare();
    turn(-1);
    require(reference.go(lookAhead) && model.go(lookAhead), "Cannot return to the look-ahead page");
    reference.prepareAhead();
    model.prepareAhead();
    require(Probe::sliceFirst(reference) == boundary && reference.page() == 0,
            "Preparing the next slice must enter its first page");
    compare();
    interrupt(false);
    turn(-1);
    // A long slice has several starts to go back to.
    require(Probe::sliceFirst(reference) < boundary,
            "The reverse turn must cross the slice boundary");
    turn(1);
}

void parkWholeBook(EngineDocument &model)
{
    int checks = 0;
    require(model.prepareFullDocument([&] { return ++checks <= 5; })
                            == Engine::FullDocument::Stopped
                    && model.fullDocumentStarted() && !model.fullDocumentReady(),
            "The whole-book build must have started and parked");
}

void parkedBookLanguage()
{
    auto files = pagesBook();
    EngineDocument book(test::readerFonts());
    book.setChapterSlices(2);
    openResources(book, files,
                  { { "koblaze_first_spine_item", 0 }, { "koblaze_last_spine_item", 0 } });
    parkWholeBook(book);
    const auto original = TextLangMan::getMainLang();
    files["book.opf"].replace("<dc:language>en</dc:language>", "<dc:language>fr</dc:language>");
    {
        EngineDocument preview(test::readerFonts());
        openResources(preview, files, {});
    }
    require(TextLangMan::getMainLang() == U"fr" && original != U"fr",
            "The other book must change the active language");
    bool resume = true;
    lString32 resumedLanguage;
    book.prepareFullDocument([&] {
        // The caller checks once before waking the parked build.
        if (std::exchange(resume, false))
            return true;
        resumedLanguage = TextLangMan::getMainLang();
        return false;
    });
    require(resumedLanguage == original, "The parked build resumed with the other book's language");
}

void returnToEvictedBookmark()
{
    const auto files = test::engineBook(false, 10, 36);
    const QJsonObject settings{ { "font_pixels", 28 }, { "line_spacing_version", 1 } };
    EngineDocument whole(test::readerFonts());
    openResources(whole, files, settings);
    const auto chapters = whole.chapters();
    require(chapters.size() == 10 && whole.goTo(chapters[1].position) && whole.go(whole.page() + 2),
            "Cannot choose a bookmark inside the second chapter");
    const auto bookmark = whole.position();
    auto saved = settings;
    saved["koblaze_first_spine_item"] = 0;
    saved["koblaze_last_spine_item"] = 0;
    saved["position"] = bookmark;
    EngineDocument model(test::readerFonts());
    model.setChapterSlices(2);
    openResources(model, files, saved);
    require(model.position() == bookmark, "Opening did not restore the bookmark");
    parkWholeBook(model);
    for (int chapter = 2; chapter < chapters.size(); ++chapter)
        require(model.goTo(chapters[chapter].position), "Cannot jump while pagination is parked");
    require(!Probe::hasChapter(model, 1), "The bookmarked chapter must have been evicted");
    require(model.goTo(bookmark) && model.position() == bookmark,
            "Returning to an evicted bookmark changed its position");
    for (int direction : { 0, -1, 1, 1 }) {
        if (direction)
            require(model.turnInWindow(direction) && whole.go(whole.page() + direction),
                    "Cannot turn beside the restored bookmark");
        require(model.pageStart(model.page()) == whole.pageStart(whole.page())
                        && model.image(model.page()) == whole.image(whole.page()),
                "The restored bookmark or its neighbouring page differs from the whole book");
    }
    const auto shown = model.position();
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, {}, {}) && model.position() == shown
                    && model.image(model.page()) == whole.image(whole.page()),
            "Finishing the parked build moved the reader after the bookmark return");
}

void reopenAfterWholeBookPreparation()
{
    const auto first = test::engineBook(false, 3, 15);
    auto second = test::engineBook(false, 3, 30);
    second["OEBPS/c1.xhtml"].replace("Chapter 1", "Another book");
    EngineDocument reference(test::readerFonts());
    openResources(reference, second, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    for (const bool parked : { false, true }) {
        EngineDocument model(test::readerFonts());
        openFiles(model, first);
        require(model.image(0) != reference.image(0), "The books must have distinct first pages");
        if (parked)
            parkWholeBook(model);
        else
            require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
                    "Cannot prepare the first book");
        openFiles(model, second);
        require(!model.fullDocumentStarted(),
                "Opening another book retained its predecessor's pagination");
        require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && model.setChapterMode(false, {}, { 600, 800 }),
                "Cannot switch to the second whole book");
        require(model.pages() == reference.pages() && model.page() == 0,
                "The handoff restored a page count or position from the first book");
        for (const int page : { 0, 1, reference.pages() - 1 })
            require(model.pageStart(page) == reference.pageStart(page)
                            && model.image(page) == reference.image(page),
                    "The replacement book differs from an independent opening");
    }
}

// Only matched, visible unsupported writing modes on this page cause a warning.
void pageFormattingWarnings()
{
    const auto book = [](const QByteArray &css, const QByteArray &body) {
        test::BookFiles files;
        files["chapter.xhtml"] =
                "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
                "<head><title>Page warnings</title><style>"
                + css + "</style></head><body>" + body + "</body></html>";
        return test::publisherPackage("en", "Warnings", files,
                                      "<itemref idref=\"chapter.xhtml\"/>");
    };

    struct Case
    {
        const char *css;
        const char *body;
        bool warning;
    };

    const Case cases[] = {
        { "", "<p>Supported text.</p>", false },
        { ".unused{writing-mode:vertical-lr}", "<p>Supported text.</p>", false },
        { "p{writing-mode:sideways-rl}", "<p>Unsupported text.</p>", true },
        { "p{writing-mode:sideways-lr}", "<p>Unsupported text.</p>", true },
        { "p{writing-mode:tb-rl}", "<p>Unsupported text.</p>", true },
        { "p{writing-mode:vertical-lr}", "<p>Supported text.</p>", false },
        { "p{writing-mode:vertical-rl}", "<p>Supported text.</p>", false },
        { "p{writing-mode:vertical-lr}p{writing-mode:horizontal-tb}", "<p>Override.</p>", false },
        { "body{writing-mode:sideways-rl}p{writing-mode:horizontal-tb}", "<p>Override.</p>",
          false },
        { "body{writing-mode:sideways-rl}", "<p>Inherited warning.</p>", true },
        { "p{writing-mode:sideways-rl!important}p{writing-mode:horizontal-tb}", "<p>Important.</p>",
          true },
        { "p{writing-mode:sideways-rl}p{writing-mode:horizontal-tb!important}", "<p>Important.</p>",
          false },
        { "p{writing-mode:sideways-rl}p{writing-mode:initial}", "<p>Initial.</p>", false },
        { "body{writing-mode:sideways-rl}p{writing-mode:inherit}", "<p>Inherited.</p>", true },
        { "body{writing-mode:sideways-rl}p{writing-mode:unset}", "<p>Inherited.</p>", true },
        { ".bad{writing-mode:sideways-rl;display:none}",
          "<p class='bad'>Hidden.</p><p>Visible.</p>", false },
        { ".bad{writing-mode:sideways-rl;visibility:hidden}",
          "<p class='bad'>Hidden.</p><p>Visible.</p>", false },
        { ".bad{writing-mode:sideways-rl;visibility:hidden}.visible{visibility:visible}",
          "<p class='bad'><span class='visible'>Visible.</span></p>", true },
        { "p{-ms-writing-mode:tb-rl}", "<p>Legacy.</p>", true },
        { "p{-moz-writing-mode:vertical-rl}", "<p>Legacy.</p>", true },
        { "p{-o-writing-mode:vertical-lr}", "<p>Legacy.</p>", true },
        { "p{-ms-writing-mode:tb-rl;writing-mode:horizontal-tb}", "<p>Override.</p>", false },
        { "@supports(writing-mode:sideways-rl){p{writing-mode:vertical-lr}}",
          "<p>Unsupported feature query.</p>", false },
        { "@supports(-ms-writing-mode:tb-rl){p{writing-mode:vertical-lr}}",
          "<p>Unsupported feature query.</p>", false },
        { "p::before{content:'Generated';writing-mode:sideways-rl}", "<p>Supported text.</p>",
          true },
    };
    for (const auto &entry : cases) {
        EngineDocument model(test::readerFonts());
        openResources(model, book(entry.css, entry.body),
                      { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
        require(!model.image(model.page()).isNull(), "The warning fixture must draw");
        if (pageFormattingWarning(model.image(model.page())) != entry.warning) {
            std::fprintf(stderr, "Wrong page warning for CSS: %s; body: %s\n", entry.css,
                         entry.body);
            require(false, "Page warning did not follow visible computed CSS");
        }
    }
    // A skipped first word leaves no preceding underline to extend.
    const QByteArray decorated = "<p><span class='skip'>Hidden</span> <u>Visible words</u></p>";
    EngineDocument hidden(test::readerFonts()), transparent(test::readerFonts());
    openResources(hidden, book(".skip{visibility:hidden}", decorated), {});
    openResources(transparent, book(".skip{color:transparent}", decorated), {});
    require(hidden.image(0) == transparent.image(0),
            "Hidden or transparent leading words changed the following underline");
    const auto pages = book("p{page-break-before:always}.bad{writing-mode:sideways-rl}",
                            "<p>First supported page.</p><p class='bad'>Unsupported page.</p>"
                            "<p>Last supported page.</p>");
    for (bool chapter : { false, true }) {
        EngineDocument model(test::readerFonts());
        openResources(model, pages, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
        if (chapter) {
            model.setChapterSlices(6);
            QString error;
            require(model.showSpineItems(0, 0, &error), qPrintable(error));
        }
        require(model.pages() == 3, "The warning fixture must have three pages");
        for (int page = 0; page < 3; ++page) {
            require(model.go(page) && !model.image(page).isNull(), "Cannot draw warning page");
            require(pageFormattingWarning(model.image(model.page())) == (page == 1),
                    "Warning must appear and clear inside the same chapter");
        }
    }
    {
        EngineDocument model(test::readerFonts());
        openResources(model, pages, { { "font_pixels", 28 }, { "columns", 2 } });
        require(pageFormattingWarning(model.image(0)),
                "Both displayed columns contribute warnings");
        require(model.go(model.pages() - 1) && !pageFormattingWarning(model.image(model.page())),
                "A supported spread must clear the warning");
    }
    {
        const QByteArray picture =
                "<svg xmlns='http://www.w3.org/2000/svg' width='200' height='200' "
                "style='writing-mode:sideways-rl'><rect width='200' height='200' fill='red'/></svg>";
        EngineDocument model(test::readerFonts());
        openResources(model, book("", picture), {});
        require(pageFormattingWarning(model.image(0)),
                "Image-only pages retain visible style warnings");
    }
    {
        const auto notes =
                book("aside{writing-mode:sideways-rl}",
                     "<p>Normal text <a href='#note' epub:type='noteref'>1</a>.</p>"
                     "<p style='page-break-before:always'>A later supported page.</p>"
                     "<aside id='note' epub:type='footnote'><p>Unsupported note.</p></aside>");
        EngineDocument model(test::readerFonts());
        openResources(model, notes, { { "inpage_footnotes", true } });
        require(pageFormattingWarning(model.image(0)), "Displayed footnotes contribute warnings");
        require(model.go(1) && !pageFormattingWarning(model.image(1)),
                "A note outside the displayed page must not contribute a warning");
    }
    {
        const QByteArray paragraph =
                "<p>Supported text fills a cacheable book without changing its formatting.</p>";
        const auto cached =
                book(".bad{writing-mode:sideways-rl}",
                     "<p class='bad'>Unsupported first paragraph.</p>" + paragraph.repeated(700));
        QTemporaryDir directory;
        qint64 bytes = 0;
        for (const auto &data : cached)
            bytes += data.size();
        for (int pass = 0; pass < 2; ++pass) {
            EngineDocument model(test::readerFonts());
            model.setDocumentCache(directory.path(), QByteArray(64, 'w'), "page-warning-test",
                                   bytes);
            openResources(model, cached, {});
            require(model.openedFromCache() == (pass == 1),
                    "Warning fixture must reopen from the parsed cache");
            require(pageFormattingWarning(model.image(0)),
                    "Cached styles must retain unsupported intent");
            require(model.go(1) && !pageFormattingWarning(model.image(1)),
                    "Cached supported page must not warn");
            if (pass == 0)
                require(model.saveDocumentCache(), "Cannot save warning fixture cache");
        }
    }
    // A decoded image can have a box on this page without painting any pixels.
    for (const auto &fill :
         { QByteArray("fill='none'"), QByteArray("fill='red' fill-opacity='0'") }) {
        const auto transparent =
                book("",
                     "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100' "
                     "style='writing-mode:sideways-rl'><rect width='100' height='100' "
                             + fill + "/></svg>");
        EngineDocument model(test::readerFonts());
        openResources(model, transparent, {});
        require(!pageFormattingWarning(model.image(0)), "Empty and transparent SVGs must not warn");
    }
    const auto imageBook = [&](const QByteArray &css, const QImage &image) {
        auto files = book(css, "<p><img src='alpha.png' width='100' height='100'/></p>");
        QBuffer bytes(&files["alpha.png"]);
        require(bytes.open(QIODevice::WriteOnly) && image.save(&bytes, "PNG"),
                "Cannot encode alpha-mask PNG");
        files["book.opf"].replace(
                "</manifest>",
                "<item id='alpha' href='alpha.png' media-type='image/png'/></manifest>");
        return files;
    };
    {
        QImage clear(100, 100, QImage::Format_ARGB32);
        clear.fill(Qt::transparent);
        EngineDocument model(test::readerFonts());
        openResources(model, imageBook("img{writing-mode:sideways-rl}", clear), {});
        require(!pageFormattingWarning(model.image(0)), "Transparent PNGs must not warn");
    }
    for (bool visibleOpaqueHalf : { false, true }) {
        QImage mask(100, 100, QImage::Format_ARGB32);
        mask.fill(Qt::transparent);
        for (int y = 0; y < 100; ++y)
            for (int x = visibleOpaqueHalf ? 50 : 0; x < (visibleOpaqueHalf ? 100 : 50); ++x)
                mask.setPixel(x, y, qRgb(255, 0, 0));
        EngineDocument model(test::readerFonts());
        openResources(model, imageBook("p{margin-left:-80px}img{writing-mode:sideways-rl}", mask),
                      { { "font_pixels", 28 }, { "normalize_text_colors", false } });
        const auto image = model.image(0);
        bool ink = false;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                ink |= qRed(image.pixel(x, y)) != 255 || qGreen(image.pixel(x, y)) != 255
                        || qBlue(image.pixel(x, y)) != 255;
        require(ink == visibleOpaqueHalf && pageFormattingWarning(image) == visibleOpaqueHalf,
                "Only the visible alpha-bearing part of a clipped image may warn");
    }
    // Unsupported declarations retain the old horizontal fallback.
    EngineDocument plain(test::readerFonts()), unsupported(test::readerFonts());
    openResources(plain, book("", "<p>Same fallback geometry.</p>"), {});
    openResources(unsupported,
                  book("p{writing-mode:sideways-rl}", "<p>Same fallback geometry.</p>"), {});
    require(plain.image(0) == unsupported.image(0), "Warning metadata changed fallback pixels");
}

test::BookFiles publisherFontBook(QByteArray font)
{
    auto files = pagesBook();
    files["publisher.ttf"] = std::move(font);
    require(!files["publisher.ttf"].isEmpty(), "Missing publisher font fixture");
    files["book.opf"].replace(
            "</manifest>",
            "<item id='publisher-font' href='publisher.ttf' media-type='font/ttf'/></manifest>");
    for (auto it = files.begin(); it != files.end(); ++it)
        if (it.key().endsWith(".xhtml"))
            it.value().replace(
                    "</head>",
                    "<style>@font-face {font-family: Publisher; src: url('publisher.ttf');} body {font-family: Publisher;}</style></head>");
    return files;
}

// Building the whole book reads fresh chapter resources, but reuses the
// publisher font bytes already read for the same publication.
void fullDocumentKeepsPublisherFonts()
{
    const auto files =
            publisherFontBook(test::readerAssets().fontData("InstrumentSerif-Regular.ttf"));
    const auto sizes = kobalt::test::resourceSizes(files);
    auto reads = std::make_shared<std::atomic_int>(0);
    auto resources = std::make_shared<ResourceCache>(
            files.keys(),
            [files, reads](const QString &name, const ResourceCache::Sink &sink, QString *) {
                if (name == "publisher.ttf")
                    ++*reads;
                const auto bytes = files.value(name);
                return sink(bytes.constData(), bytes.size());
            },
            std::make_shared<std::atomic_bool>(false));
    EngineDocument model(test::readerFonts());
    QString error;
    setChapterModeOverride(1);
    const bool opened = model.openResources(resources, sizes, { 600, 800 },
                                            { { "font_face", "" }, { "font_pixels", 28 } }, &error);
    setChapterModeOverride(-1);
    require(opened && reads->load() == 1, "The chapter must read its publisher font");
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "The publisher-font book must build beside its chapter");
    require(reads->load() == 1, "The whole build read the same publisher font again");
}

// A page request interrupts chapter-place reads without keeping a partial
// result or skipping that place when the idle work resumes.
void interruptedChapterPlace()
{
    EngineDocument model(test::readerFonts());
    openResources(model, pagesBook(), { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    const auto target = model.pageStart(10), later = model.pageStart(11);
    const auto retry = model.pageStart(12), last = model.pageStart(13);
    require(model.spineItemOf(target) == 1 && model.spineItemOf(later) == 1 && target != later,
            "The target must be in the long chapter");
    model.setChapterSlices(6);
    QString error;
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    model.setChapters({ { "Later", target }, { "Next page", later }, { "Duplicate", target } }, {});
    int checks = 0;
    require(Probe::measurePlace(model, [&] { return ++checks != 5; }) && checks > 4,
            "Chapter-place measurement did not stop during its read or parse");
    require(Probe::measuredPlaces(model) == 0 && Probe::textPlaces(model) == 0,
            "An interrupted chapter place was kept or skipped");
    require(!Probe::measurePlace(model, {}) && Probe::measuredPlaces(model) == 3
                    && Probe::textPlaces(model) == 2,
            "A single idle step must retry both distinct chapter places in the same file");

    auto &source = Probe::source(model);
    auto &places = source.book->places;
    const auto cachedWords = places.value(later).wordsBefore;
    const QString plate = QStringLiteral("/body/DocFragment[3]/body/div/svg");
    require(Probe::measure(model, plate) < 0 && places.contains(plate),
            "A completed scan of an image-only chapter must be remembered");
    require(cachedWords >= 0, "The first batch must keep its word prefixes");
    source.pageEstimate.chapterPlaces = 0;
    places.remove(target);
    PageEstimateFraction expected;
    {
        EngineDocument fresh(test::readerFonts());
        openResources(fresh, pagesBook(), { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
        require(Probe::measure(fresh, target) > 0, "Cannot measure the fresh chapter position");
        expected = Probe::source(fresh).book->places.value(target);
    }
    const QString start = QStringLiteral("/body/DocFragment[2].0");
    model.setChapters({ { "Start", start },
                        { "Missing", target },
                        { "Retry", retry },
                        { "Cached", later },
                        { "Last", last } },
                      {});
    QTemporaryDir empty;
    require(empty.isValid(), "Cannot create an empty source for a failed chapter read");
    const auto original = source.container;
    source.container = LVOpenDirectory(lString8(empty.path().toUtf8().constData()));
    require(!source.container.isNull() && Probe::measurePlace(model, {})
                    && Probe::measuredPlaces(model) == 2 && places.value(start).fraction == 0
                    && places.value(start).wordsBefore == 0 && !places.contains(target)
                    && !places.contains(retry) && !places.contains(last),
            "A failed batch must retain only the independently resolved fragment start");
    require(Probe::measure(model, target) < 0 && !places.contains(target),
            "A failed individual read must leave the position available for retry");
    require(Probe::mayContain(model, 1, "quasar") && !source.book->searchTexts.contains(1),
            "A failed search read must allow a match without caching a negative result");
    source.container = original;
    require(!Probe::mayContain(model, 1, "quasar") && source.book->searchTexts.contains(1),
            "Search did not retry after access returned");
    require(Probe::measure(model, target) == expected.fraction && expected.fraction > 0
                    && places.value(target).wordsBefore == expected.wordsBefore,
            "Retrying the original position lost its fraction or word count");
    while (places.size() < OpenBook::maxPlaces) {
        const auto old = QString::number(places.size());
        places.insert(old, PageEstimateFraction{ 0, 0 });
    }
    require(!Probe::measurePlace(model, {}) && places.value(retry).wordsBefore >= 0
                    && places.value(last).wordsBefore >= 0
                    && places.value(later).wordsBefore == cachedWords
                    && !places.contains(QStringLiteral("42")),
            "Retry and eviction must keep the recovered and previously cached word prefixes");
    while (model.refinePageEstimate()) { }
    require(model.wordCounts().total > 0, "Cannot count the chapters before the range read");
    places.remove(target);
    source.container = LVOpenDirectory(lString8(empty.path().toUtf8().constData()));
    require(model.mainWordRange(target, later, {}).count() < 0 && !places.contains(target),
            "A missing prefix must leave the word range unknown");
    source.container = original;
    require(model.mainWordRange(target, later, {}).count() == cachedWords - expected.wordsBefore
                    && places.value(target).wordsBefore == expected.wordsBefore,
            "The same word range did not recover when access returned");
    const auto book = source.book;
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, {}, {}) && Probe::source(model).book == book,
            "The recovered source measurements did not cross the handoff");
    model.releaseRetired();
    book->places.remove(target);
    book->searchTexts.clear();
    require(Probe::measure(model, target) == expected.fraction
                    && book->places.value(target).wordsBefore == expected.wordsBefore
                    && !Probe::mayContain(model, 1, "quasar"),
            "Recomputing an evicted entry after handoff changed the result");
}

// A section preview shortens the spine. The two copies of the same file
// must still have distinct positions in the book that owns the indexes.
void sharedBookText()
{
    test::BookFiles files;
    files["first.xhtml"] = test::publisherHtml("<p>Beginning</p>");
    files["other.xhtml"] = test::publisherHtml("<p>Later passage</p><p>Lantern</p>");
    files = test::publisherPackage("en", "Repeated", files,
                                   "<itemref idref='first.xhtml'/><itemref idref='other.xhtml'/>"
                                   "<itemref idref='other.xhtml'/>");
    EngineDocument model(test::readerFonts());
    openResources(model, files, { { "font_pixels", 28 } });
    const auto book = Probe::source(model).book;
    require(!Probe::mayContain(model, 0, "lantern"), "Unexpected first chapter search hit");
    for (int item : { 1, 2 }) {
        const auto saved =
                QStringLiteral("/body[1]/DocFragment[%1]/body[1]/p[2]/text()[1].0").arg(item + 1);
        require(model.goTo(saved), "Cannot select the repeated passage");
        EngineDocument preview(test::readerFonts());
        QString error;
        require(preview.openPreview(model, { 600, 800 }, &error), qPrintable(error));
        const auto local = preview.position();
        require(Probe::source(preview).book == book && spineItemIndex(local) == 0
                        && Probe::mayContain(preview, 0, "lantern")
                        && book->searchTexts.contains(item)
                        && !Probe::mayContain(model, 0, "lantern"),
                "Preview search used another spine occurrence");
        require(Probe::measure(preview, local) > 0 && book->places.contains(saved)
                        && !book->places.contains(local),
                "Preview text measurement used its shortened spine");
    }
    require(model.setChapterMode(true, {}, {}) && Probe::source(model).book == book
                    && model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && Probe::sharedText(model) && model.setChapterMode(false, {}, {})
                    && Probe::source(model).book == book,
            "Switching layouts lost the shared text indexes or reused resource access");
    require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 36 } }))
                    && Probe::source(model).book == book && book->searchTexts.contains(0)
                    && book->searchTexts.contains(1) && book->searchTexts.contains(2),
            "Changing type size discarded folded chapter text");
    files["first.xhtml"] = test::publisherHtml("<p>Lantern</p>");
    openResources(model, files, { { "font_pixels", 28 } });
    require(Probe::source(model).book != book && Probe::mayContain(model, 0, "lantern"),
            "Another opening reused the previous publication's search filter");
}

// The layout at the open gives its pages, also of a spine item without text
// such as a cover.
void openObserved()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    require(Probe::windowFirst(model) == 0 && Probe::spineItemText(model) == 0,
            "The book must open on a cover without text");
    require(Probe::map(model).completeItems().value(0, -1) == model.pages(),
            "The cover at the open counts with its pages");
}

// Read forward from the start, the page number is the page that was turned,
// through slices, spine items without text and a unit of spine items. At
// the end the page and the total are the real total, which is not estimated.
// Without measuring, no number is shown until every spine item is counted.
void forwardPages()
{
    for (const bool measure : { true, false }) {
        EngineDocument model(test::readerFonts());
        openFiles(model, pagesBook(), true);
        if (measure) {
            while (model.refinePageEstimate()) { }
        }
        int turned = 1, units = 0;
        auto rough = model.roughPages();
        QSet<int> items, slices;
        for (;;) {
            require(measure ? rough.page == turned : rough.page == 0 || rough.page == turned,
                    qPrintable(QString("Page %1 shown on turned page %2")
                                       .arg(rough.page)
                                       .arg(turned)));
            require(rough.pages == 0 || rough.pages >= rough.page, "The total is before the page");
            items.insert(model.spineItemOf(model.position()));
            if (Probe::sliceFirst(model) > 0)
                slices.insert(Probe::sliceFirst(model));
            units += Probe::windowLast(model) > Probe::windowFirst(model);
            model.prepareAhead();
            if (!model.turnInWindow(1))
                break;
            ++turned;
            rough = model.roughPages();
        }
        std::printf("forward pages (%s): %d pages, last %d of %d, %d slice starts, %d pages in "
                    "units, %lld spine items\n",
                    measure ? "measured" : "not measured", turned, rough.page, rough.pages,
                    int(slices.size()), units, qlonglong(items.size()));
        require(slices.size() > 2 && units > 0 && items.size() == 6,
                "The book must have slices, a unit and pages in every spine item");
        require(rough.page == turned && rough.pages == turned && !rough.pagesEstimated,
                "The last page is the real total, which is not estimated");
    }
}

// Idle estimate work also measures chapter positions.
void chaptersMeasuredInIdle()
{
    EngineDocument model(test::readerFonts());
    openResources(model, pagesBook(), { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    model.setChapterSlices(6);
    QString error;
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    while (model.refinePageEstimate()) { }
    const auto estimated = model.roughPages();
    require(estimated.pages > 0 && estimated.pagesEstimated, "The estimate must give a total");
    // The idle steps also measured where the chapters start. The first page
    // after them asks for the book page of every chapter and must not read
    // one file for each.
    const int places = Probe::textPlaces(model);
    QStringList chapterStarts;
    for (const auto &chapter : model.chapters())
        chapterStarts.append(chapter.position);
    require(chapterStarts.size() > 2 && !model.bookPages(chapterStarts).isEmpty(),
            "The fixture needs chapters");
    require(places > 0 && Probe::textPlaces(model) == places,
            "The book pages of the chapters must be measured in idle time");
}

// The previous chapter is a placeholder in chapter mode. Its class only
// participates in the sibling selector when the whole book is laid out.
void hiddenHeadingAtHandoff(QSize viewport)
{
    auto files = test::engineBook(false, 4, 50);
    for (const auto &name : { "OEBPS/c3.xhtml", "OEBPS/c4.xhtml" })
        files[name].replace("<html ", "<html class='chapter' ");
    files["OEBPS/c4.xhtml"].replace("</head>",
                                    "<style>.chapter + .chapter h1 {display:none}</style></head>");
    const QJsonObject settings{ { "font_pixels", 28 }, { "two_columns_landscape", true } };

    for (const bool prepared : { true, false }) {
        EngineDocument model(test::readerFonts());
        openResources(model, files, settings, viewport);
        model.setChapterSlices(chapterSlicePages());
        QString error;
        require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
        require(model.pageExcerpt(0).startsWith("Chapter 4"),
                "The chapter heading must be visible");
        require(model.turnInWindow(1), "Cannot turn past the heading");
        const auto next = model.position();
        require(model.turnInWindow(-1), "Cannot return to the chapter heading");
        const auto heading = model.position();
        if (prepared) {
            EngineDocument whole(test::readerFonts());
            openResources(whole, files, settings, viewport);
            require(whole.goTo(next) && whole.page() > 0,
                    "Cannot reach the passage after the hidden heading");
            const int page = whole.page();
            const auto cover = whole.pageStart(0);
            require(whole.pagesOf({ heading, cover, next }) == QVector<int>({ -1, 0, page })
                            && whole.bookPages({ heading, cover, next })
                                    == QVector<int>({ -1, 1, page + 1 }),
                    "A hidden heading must not be assigned the cover page");
            require(!whole.goTo(heading) && whole.page() == page && whole.position() == next,
                    "A jump to a hidden heading must keep the displayed passage");
            while (model.refinePageEstimate()) { }
            require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
                    "Cannot prepare the whole book");
            // The heading is hidden in the whole book, but its first paragraph is on screen.
            const int first =
                    whole.pagesOf({ "/body/DocFragment[4]/body/p[1]/span/text().0" }).value(0, -1);
            if (viewport.width() > viewport.height()) {
                require(model.bookPages({ heading, cover, next })
                                == QVector<int>({ first + 1, 1, page + 1 }),
                        "A heading hidden in the whole book must keep its chapter's label");
                require(model.bookPages({ heading, next }, [] { return false; }).isEmpty(),
                        "Cancelled two-column labels returned a partial batch");
            }
            const auto count = model.roughPages();
            require(first > 0 && count.page == first + 1 && count.pages == whole.pages()
                            && !count.pagesEstimated,
                    qPrintable(QString("Chapter 4 showed %1/%2 after pagination, expected %3/%4")
                                       .arg(count.page)
                                       .arg(count.pages)
                                       .arg(first + 1)
                                       .arg(whole.pages())));
        }
        require(!model.setChapterMode(false, {}, {}),
                "A heading hidden in the whole book must not move the reader to the cover");
        require(model.bookFraction() >= 0 && model.position() == heading && model.turnInWindow(1)
                        && model.position() == next,
                "The next turn must reach the same passage in the chapter");
    }
}

// The heading is visible in the whole book only because its preceding
// chapter participates in the selector. A font edit opens the chapter alone.
void hiddenHeadingOnChapterReflow()
{
    auto files = test::engineBook(false, 2, 12);
    for (const auto &name : { "OEBPS/c1.xhtml", "OEBPS/c2.xhtml" })
        files[name].replace("<html ", "<html class='chapter' ");
    files["OEBPS/c2.xhtml"].replace("</head>",
                                    "<style>h1 {display:none} .chapter + .chapter h1 "
                                    "{display:block}</style></head>");
    EngineDocument model(test::readerFonts());
    openResources(model, files, { { "font_pixels", 28 } });
    int headingPage = -1;
    for (int page = 1; page < model.pages(); ++page)
        if (model.pageExcerpt(page).startsWith("Chapter 2")) {
            headingPage = page;
            break;
        }
    require(headingPage > 0 && model.go(headingPage), "Cannot reach the visible second heading");
    const auto position = model.position();
    const auto image = model.image(model.page());
    require(!model.setChapterMode(true, appearance::Patch(QJsonObject{ { "font_pixels", 32 } }),
                                  {}),
            "A chapter without the displayed passage must refuse the font-change handoff");
    require(model.bookFraction() < 0 && model.page() == headingPage && model.position() == position
                    && model.image(model.page()) == image,
            "A refused font-change handoff must leave the original document usable");
}

// Hybrid rendering builds the document of the whole book beside the chapter
// that is shown, and then shows it: the same page, the pages of the whole
// book, and no new load. A try that is stopped leaves nothing behind.
void fullDocument()
{
    EngineDocument model(test::readerFonts());
    openResources(model, pagesBook(), { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    QStringList whole;
    for (int page = 0; page < model.pages(); ++page)
        whole.append(model.pageStart(page));
    model.setChapterSlices(6);
    QString error;
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    for (int turn = 0; turn < 9; ++turn)
        require(model.turnInWindow(1), "The fixture is too short to read on");
    const auto start = model.pageStart(model.page());
    const int wholePage = whole.indexOf(start);
    require(wholePage > 0, "The page of chapter mode must be a page of the whole book");

    require(model.prepareFullDocument([] { return false; }) == Engine::FullDocument::Stopped
                    && !Probe::fullView(model),
            "A stopped try must leave no document");
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "The whole book must build beside the chapter");
    const auto *full = Probe::fullView(model);
    require(full && model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && Probe::fullView(model) == full,
            "A prepared document must stay until it is shown");
    // Simulate a prepared document without the chapter of the shown place.
    // Resolving that place must fail without replacing the usable chapter.
    const auto beforeFailedSwitch = model.position();
    const auto beforeFailedImage = model.image(model.page());
    const auto *chapter = Probe::view(model);
    Probe::omitPreparedChapter(model);
    require(!model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {}),
            "A prepared document without the reading place must not be shown");
    require(Probe::view(model) == chapter && model.position() == beforeFailedSwitch
                    && model.image(model.page()) == beforeFailedImage,
            "A failed switch changed the reading page");
    // The same build would fail the same way: it is not offered or built
    // again for this appearance.
    require(!model.fullDocumentReady()
                    && model.prepareFullDocument({}) == Engine::FullDocument::None,
            "A refused whole-book document must not be offered again");
    // The rest of the test goes on with a new build for the same pages.
    Probe::forgetRefusedFullDocument(model);
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "The whole book must build again once the refusal is forgotten");
    full = Probe::fullView(model);
    // The reader went on in the chapter meanwhile.
    require(model.turnInWindow(1), "The fixture is too short to read on");
    const auto shown = model.pageStart(model.page());
    require(model.bookFraction() >= 0, "The chapter is still shown");
    require(model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {}),
            "The prepared document must be shown");
    std::printf("full document: page %d of %d after the switch, whole book page %d of %d\n",
                model.page() + 1, model.pages(), wholePage + 2, int(whole.size()));
    require(Probe::view(model) == full, "The switch must show the prepared document, not load one");
    require(model.bookFraction() < 0 && model.pages() == whole.size()
                    && model.page() == wholePage + 1 && model.pageStart(model.page()) == shown,
            "After the switch the reader is on the same page of the whole book");

    // Another font size drops a prepared document.
    EngineDocument other(test::readerFonts());
    openFiles(other, pagesBook());
    require(other.prepareFullDocument({}) == Engine::FullDocument::Ready, "The whole book builds");
    require(other.applyAppearance(appearance::Patch(qt::object({ { "font_pixels", 32 } }))),
            "Cannot change the font size");
    require(other.prepareFullDocument([] { return false; }) == Engine::FullDocument::Stopped
                    && !Probe::fullView(other),
            "A document for another font size must not stay");

    // A build that is parked is given up without a wait when the font size
    // changes, and when its book closes.
    int seen = 0;
    require(other.prepareFullDocument([&] { return ++seen <= 5; }) == Engine::FullDocument::Stopped,
            "The build must park");
    require(other.applyAppearance(appearance::Patch(qt::object({ { "font_pixels", 28 } }))),
            "Cannot change the font size with a parked build");
    seen = 0;
    require(other.prepareFullDocument([&] { return ++seen <= 5; }) == Engine::FullDocument::Stopped,
            "A new build must start for the new font size");
    require(other.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "The new build must finish");
    EngineDocument closing(test::readerFonts());
    openFiles(closing, pagesBook());
    seen = 0;
    require(closing.prepareFullDocument([&] { return ++seen <= 5; })
                    == Engine::FullDocument::Stopped,
            "The build must park before its book closes");
}

// The build of the whole book parks at a stop check when other work needs
// the engine, and goes on from there. Parked after every few checks, with
// chapter work on the engine in between, it must still give the document of
// a load that was never stopped: the same pages, with the same pixels.
void parkedFullDocument(const std::function<void(EngineDocument &)> &openWhole, int item,
                        const char *name, int checks = 7,
                        const std::function<void(EngineDocument &)> &openChapter = {},
                        const std::function<void()> &between = {})
{
    const auto record = [](EngineDocument &model, int page) {
        const QImage image = model.image(page);
        return model.pageStart(page) + ' ' + test::pageChecksum(image);
    };
    QStringList reference;
    QJsonValue referenceRead;
    {
        EngineDocument whole(test::readerFonts());
        openWhole(whole);
        for (int page = 0; page < whole.pages(); ++page)
            reference.append(record(whole, page));
        referenceRead = whole.state().value("page_estimate").toObject().value("read");
    }
    EngineDocument model(test::readerFonts());
    QString error;
    if (openChapter) {
        // A book that opens as a chapter, with its own setup.
        openChapter(model);
    } else {
        openWhole(model);
        model.setChapterSlices(6);
        require(model.showSpineItems(item, item, &error) && model.go(0), qPrintable(error));
    }
    int parks = 0;
    for (;;) {
        // A different number of checks each time, so that the build parks
        // in every kind of place.
        const int budget = 1 + parks % checks;
        int seen = 0;
        const auto result = model.prepareFullDocument([&] { return ++seen <= budget; });
        if (result == Engine::FullDocument::Ready)
            break;
        require(result == Engine::FullDocument::Stopped && parks < 2000000,
                "The build must park and go on until it is ready");
        ++parks;
        // Other work has the engine now: page turns, a jump to another
        // chapter and a drawn page.
        if (parks % 5 == 0)
            require(model.showSpineItems(item + parks % 3, item + parks % 3, &error),
                    qPrintable(error));
        else if (!model.turnInWindow(parks % 2 ? 1 : -1))
            model.turnInWindow(parks % 2 ? -1 : 1);
        if (parks % 3 == 0)
            model.image(model.page());
        if (between)
            between();
    }
    require(Probe::wholeBookStartsFound(model),
            "The build must find where the spine items start before the switch");
    require(model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {}),
            "The prepared document must be shown");
    require(model.pages() == reference.size(), "A parked build changed the page count");
    require(!referenceRead.isUndefined()
                    && model.state().value("page_estimate").toObject().value("read")
                            == referenceRead,
            "A parked build changed the pages of a spine item");
    int different = 0;
    for (int page = 0; page < model.pages(); ++page)
        different += record(model, page) != reference[page];
    std::printf("parked build (%s): %d parks, %d pages, %d differ\n", name, parks,
                int(reference.size()), different);
    require(parks > 50, "The fixture must park the build many times");
    require(different == 0, "A parked build changed a page");
}

// The switch to the whole book resolves the place of the page on screen in
// the whole-book document. Walks a book in chapter mode and asks the whole
// book for the place of every page.
void handoffWalk(const QByteArray &text, int slicePages = 0, QSize viewport = { 600, 800 },
                 QJsonObject settings = { { "font_pixels", 28 }, { "line_spacing_version", 1 } })
{
    QString error;
    EngineDocument whole(test::readerFonts());
    require(whole.open(text, viewport, settings, &error), qPrintable(error));
    EngineDocument model(test::readerFonts());
    const auto previousPages = qgetenv("KOBALT_CHAPTER_PAGES");
    if (slicePages > 0)
        qputenv("KOBALT_CHAPTER_PAGES", QByteArray::number(slicePages));
    setChapterModeOverride(1);
    const bool opened = model.open(text, viewport, settings, &error);
    if (slicePages > 0) {
        if (previousPages.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previousPages);
    }
    setChapterModeOverride(-1);
    require(opened && model.bookFraction() >= 0, qPrintable(error));
    int pages = 0, unresolved = 0, otherStart = 0, otherPixels = 0, compared = 0;
    for (;;) {
        const auto place = model.position();
        ++pages;
        if (slicePages > 0)
            require(whole.go(pages == 1 ? whole.pages() - 1 : 0) && whole.page() != pages - 1,
                    "Start the anchor lookup on a different page");
        if (place.isEmpty() || !whole.goTo(place)) {
            if (++unresolved <= 5)
                std::printf("unresolved place on chapter page %d: %s\n", pages, qPrintable(place));
        }
        if (slicePages > 0 && whole.page() != pages - 1) {
            // An empty page has no text anchor of its own. Its bookmark can
            // resolve to the adjacent page, but a page with ink must round-trip.
            const auto image = model.image(model.page());
            require(!image.isNull(), "The chapter page must render");
            auto paper = image;
            paper.fill(Qt::white);
            require(!place.isEmpty() && qAbs(whole.page() - (pages - 1)) == 1 && image == paper,
                    "A mixed-layout reading position must resolve to its displayed page");
        }
        // Compare by page index so an empty page is still checked.
        if (pages <= whole.pages() && whole.go(pages - 1)) {
            if (whole.pageStart(whole.page()) != model.pageStart(model.page()) && ++otherStart <= 5)
                std::printf("other page start at chapter page %d: %s / %s\n", pages,
                            qPrintable(model.pageStart(model.page())),
                            qPrintable(whole.pageStart(whole.page())));
            if (slicePages > 0 || qEnvironmentVariableIsSet("KOBALT_HANDOFF_ALL_PAGES")
                || pages % 5 == 0) {
                ++compared;
                if (!test::samePixels(whole.image(whole.page()), model.image(model.page()))
                    && ++otherPixels <= 5) {
                    std::printf("other pixels at chapter page %d: %s\n", pages, qPrintable(place));
                    const auto folder = qEnvironmentVariable("KOBALT_HANDOFF_CAPTURE_DIR");
                    if (!folder.isEmpty()) {
                        require(QDir().mkpath(folder), "Cannot create handoff capture directory");
                        require(whole.image(whole.page())
                                                .save(folder + QString("/whole-%1.png").arg(pages))
                                        && model.image(model.page())
                                                   .save(folder
                                                         + QString("/chapter-%1.png").arg(pages)),
                                "Cannot save handoff mismatch images");
                    }
                }
            }
        }
        require(pages <= whole.pages() * 2 + 50, "The chapter walk did not reach the end");
        if (!model.turnInWindow(1))
            break;
    }
    std::printf("handoff walk: %d chapter pages, %d whole-book pages, %d unresolved, "
                "%d other page starts, %d of %d compared pages with other pixels\n",
                pages, whole.pages(), unresolved, otherStart, otherPixels, compared);
    require(unresolved == 0, "A chapter page has no place in the whole book");
    require(pages == whole.pages() && otherStart == 0 && otherPixels == 0,
            "Chapter pages differ from the whole book");
}

void flexRowHandoff()
{
    QByteArray body;
    for (int row = 0; row < 100; ++row) {
        body += "<div style='display:flex;flex-wrap:wrap;justify-content:center'>";
        for (int item = 0; item < 5; ++item)
            body += "<div>Series " + QByteArray::number(row) + " item " + QByteArray::number(item)
                    + ".</div>";
        body += "</div>";
    }
    QTemporaryDir dir;
    const auto files = test::publisherPackage("en", "Flex rows",
                                              { { "rows.xhtml", test::publisherHtml(body) } },
                                              "<itemref idref='rows.xhtml'/>");
    require(dir.isValid() && test::writeBook(dir.path(), "rows.epub", files), "Create flex rows");
    QFile file(dir.filePath("rows.epub"));
    require(file.open(QIODevice::ReadOnly), "Read flex rows");
    handoffWalk(file.readAll(), 2);
}

// A parked build must not reuse another book's font bytes, even when the
// publisher gave both fonts the same file name and the same byte length.
void parkedPublisherFonts()
{
    auto first = test::readerAssets().fontData("InstrumentSerif-Regular.ttf");
    auto second = test::readerAssets().fontData("IBMPlexSans-Regular.ttf");
    require(!first.isEmpty() && !second.isEmpty(), "Missing publisher font fixtures");
    const int bytes = qMax(first.size(), second.size());
    first.append(QByteArray(bytes - first.size(), '\0'));
    second.append(QByteArray(bytes - second.size(), '\0'));
    const auto book = publisherFontBook(first), other = publisherFontBook(second);
    const QJsonObject settings{ { "font_face", "" }, { "font_pixels", 28 } };
    parkedFullDocument([&](EngineDocument &model) { openResources(model, book, settings); }, 1,
                       "publisher fonts with another book", 13, {},
                       [&] {
                           EngineDocument intruder(test::readerFonts());
                           setChapterModeOverride(1);
                           openResources(intruder, other, settings);
                           setChapterModeOverride(-1);
                           intruder.image(0);
                       });
}

void parkedQuoteLevels()
{
    TextLangMan::resetCounters();
    const auto tag = [](int i) { return lString32(U"en-x-") + lString32::itoa(i); };
    for (int i = 0; i < 70; ++i) {
        auto *language = TextLangMan::getTextLangCfg(tag(i), true);
        for (int depth = 0; depth <= i; ++depth)
            language->getOpeningQuote();
    }
    const auto saved = TextLangMan::koblazeQuoteLevels();
    require(saved.size() == 70, "All open quote levels must be saved");
    TextLangMan::resetCounters();
    for (int i = 69; i >= 0; --i)
        TextLangMan::getTextLangCfg(tag(i), true);
    TextLangMan::getTextLangCfg(U"fr", true)->getOpeningQuote();
    TextLangMan::koblazeSetQuoteLevels(saved);
    auto restored = TextLangMan::koblazeQuoteLevels();
    require(restored.size() == saved.size(), "A parked language was lost");
    for (const auto &level : saved)
        require(std::find(restored.begin(), restored.end(), level) != restored.end(),
                "A preview changed quote nesting");
    TextLangMan::resetCounters();
}

void parkedVariableFont()
{
    const auto book = pagesBook();
    EngineDocument preview(test::readerFonts());
    openResources(preview, book, { { "font_face", "Libron" }, { "font_pixels", 28 } });
    const auto catalog = discoverReadingFonts(test::readerFonts().sources);
    for (const auto &font : catalog) {
        for (const auto &file : font.files) {
            if (QFileInfo(file).fileName() != "AmstelvarAlpha-VF.ttf")
                continue;
            const QJsonObject settings{ { "font_face", font.family },
                                        { "font_weight", font.weightAxis.maximum },
                                        { "font_optical_size", font.opticalSizeAxis.maximum },
                                        { "font_pixels", 28 },
                                        { "line_spacing_version", 1 } };
            parkedFullDocument([&](EngineDocument &model) { openResources(model, book, settings); },
                               3, "variable font with a static preview", 13, {},
                               [&] { preview.image(0); });
            return;
        }
    }
    require(false, "Missing variable font fixture");
}

// A book that is in the parsed-book cache gives the whole book without
// parsing: the try right after a book opens takes it. A book that is not
// there waits until the reader asks for the whole build.
void fullDocumentFromCache(const QByteArray &bytes)
{
    const Page page;
    QTemporaryDir cacheRoot;
    require(cacheRoot.isValid(), "Cannot create a document cache directory");
    const auto directory = cacheRoot.path() + "/.cache";
    const QByteArray fingerprint(64, 'b'), other(64, 'c'), policy("hybrid-test");
    QString error;
    {
        EngineDocument whole(test::readerFonts());
        whole.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
        require(whole.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
        require(!whole.openedFromCache() && whole.saveDocumentCache(),
                "Cannot save the parsed book");
    }
    const auto chapter = [&](EngineDocument &model, const QByteArray &key) {
        model.setDocumentCache(directory, key, policy, 1024 * 1024);
        require(model.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
        model.setChapterSlices(6);
        require(model.showSpineItems(1, 1, &error) && model.go(0), qPrintable(error));
    };
    EngineDocument cached(test::readerFonts());
    chapter(cached, fingerprint);
    require(cached.prepareFullDocument({}, true) == Engine::FullDocument::Ready,
            "A book in the cache must give the whole book without parsing");
    // Opened as a chapter from the start, so that nothing is in the cache.
    EngineDocument fresh(test::readerFonts());
    setChapterModeOverride(1);
    fresh.setDocumentCache(directory, other, policy, 1024 * 1024);
    const bool chapters = fresh.open(bytes, page.viewport, page.settings(), &error);
    setChapterModeOverride(-1);
    require(chapters && fresh.bookFraction() >= 0, qPrintable(error));
    require(fresh.prepareFullDocument({}, true) == Engine::FullDocument::None
                    && !Probe::fullView(fresh),
            "A book that is not in the cache must not be parsed before the user reads");
    require(fresh.prepareFullDocument({}, true) == Engine::FullDocument::None,
            "The cache is not asked again for the same page");
    require(fresh.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "The whole build must still work");
}

// The word count of a whole book goes into its parsed-book cache, also when
// the cache file was written before the count. A cached opening then reads it
// instead of counting the book again.
void wordCountsInCache(const QByteArray &bytes)
{
    const Page page;
    QTemporaryDir cacheRoot;
    require(cacheRoot.isValid(), "Cannot create a document cache directory");
    const auto directory = cacheRoot.path() + "/.cache";
    const QByteArray fingerprint(64, 'd'), policy("word-count-test");
    QString error;
    const auto open = [&](EngineDocument &model) {
        model.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
        require(model.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
    };
    // A cache file without the count, as an opening that was left before
    // its count leaves it.
    {
        EngineDocument first(test::readerFonts());
        open(first);
        require(first.saveDocumentCache(), "Cannot save the parsed book");
    }
    qint64 total = -1;
    {
        EngineDocument second(test::readerFonts());
        open(second);
        require(second.openedFromCache(), "The book must open from its cache");
        const auto counts = second.wordCounts({});
        require(counts.total > 0 && !counts.cached, "The cache must not have the count yet");
        total = counts.total;
        require(second.saveDocumentCache(), "Cannot save the count");
    }
    EngineDocument third(test::readerFonts());
    open(third);
    const auto counts = third.wordCounts({});
    require(third.openedFromCache() && counts.cached && counts.total == total,
            "A cached opening must read the word count, not count the book again");
}

// The parsed-book cache can be written in short steps while the reader
// reads. A book saved that way opens from the cache with the same pages.
void documentCacheInSteps(const QByteArray &bytes)
{
    const Page page;
    QTemporaryDir cacheRoot;
    require(cacheRoot.isValid(), "Cannot create a document cache directory");
    const auto directory = cacheRoot.path() + "/.cache";
    const QByteArray fingerprint(64, 'e'), policy("step-test");
    QString error;
    QStringList starts;
    QImage shown;
    int steps = 0;
    {
        EngineDocument whole(test::readerFonts());
        whole.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
        require(whole.open(bytes, page.viewport, page.settings(), &error), qPrintable(error));
        for (int page = 0; page < whole.pages(); ++page)
            starts.append(whole.pageStart(page));
        // Pages are turned between the steps, as the reader does.
        while (!whole.saveDocumentCacheStep(1)) {
            require(++steps < 100000, "The steps must end");
            whole.go(steps % whole.pages());
            whole.image(whole.page());
        }
        require(whole.go(whole.pages() / 2), "Cannot go to the middle");
        shown = whole.image(whole.page());
        // Nothing is left for the close.
        require(whole.saveDocumentCacheStep(1), "A saved cache must need no more steps");
    }
    require(steps > 1, "The fixture must take more than one step");
    EngineDocument cached(test::readerFonts());
    cached.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
    require(cached.open(bytes, page.viewport, page.settings(), &error) && cached.openedFromCache(),
            "A book saved in steps must open from its cache");
    QStringList cachedStarts;
    for (int page = 0; page < cached.pages(); ++page)
        cachedStarts.append(cached.pageStart(page));
    require(cachedStarts == starts && cached.go(cached.pages() / 2)
                    && cached.image(cached.page()) == shown,
            "A book saved in steps must open with the same pages");
}

// Abandonment can happen after a cached document opened, at its word count.
// Its destructor must not save the unfinished reflow, and the cache file that
// it opened stays as it was.
void abandonedOpenedDocument(const QByteArray &bytes)
{
    QTemporaryDir root;
    require(root.isValid(), "Cannot create the abandoned-build fixture");
    const auto directory = root.path() + "/.cache";
    const QByteArray fingerprint(64, 'f'), policy("abandoned-open-test");
    const QJsonObject settings{ { "font_pixels", 28 }, { "line_spacing_version", 1 } };
    QString error;
    {
        EngineDocument writer(test::readerFonts());
        writer.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
        require(writer.open(bytes, { 600, 800 }, settings, &error) && writer.saveDocumentCache(),
                "Cannot seed the abandoned-build cache");
    }
    const auto cacheFiles = [&directory] {
        QMap<QString, QByteArray> files;
        for (const auto &name : QDir(directory).entryList({ "*.cr3" }, QDir::Files)) {
            QFile file(directory + "/" + name);
            require(file.open(QIODevice::ReadOnly), "Cannot read the abandoned-build cache");
            files[name] = QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
        }
        return files;
    };
    const auto seeded = cacheFiles();
    require(seeded.size() == 1, "The abandoned-build cache was not written");
    EngineDocument model(test::readerFonts());
    model.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
    auto changed = settings;
    changed["font_pixels"] = 32;
    setChapterModeOverride(1);
    const bool opened = model.open(bytes, { 600, 800 }, changed, &error);
    setChapterModeOverride(-1);
    require(opened, qPrintable(error));
    initializeDiagnostics(root.path() + "/logs");
    pauseDiagnostics(false);
    auto ended = std::make_shared<std::atomic_bool>(false);
    setDiagnosticObserver([ended](const QJsonObject &event) {
        if (event.value("event") == "operation-end" && event.value("operation") == "engine-open")
            ended->store(true);
    });
    const auto reset = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    require(model.prepareFullDocument([ended] { return !ended->load(); })
                            == Engine::FullDocument::Stopped
                    && ended->load(),
            "The cached build must park after opening and before counting words");
    Probe::abandonFullBuild(model);
    setDiagnosticObserver({});
    pauseDiagnostics(true);
    require(cacheFiles() == seeded, "An abandoned opened build changed the cache that it opened");
    EngineDocument restored(test::readerFonts());
    restored.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
    require(restored.open(bytes, { 600, 800 }, settings, &error), qPrintable(error));
    require(restored.openedFromCache(), "An abandoned opened build lost the cache that it opened");
}

// Dark mode, the outline weight, ruled lines and the text colors move no text
// to another page, so they are not in the key of the page estimate. They change
// the pixels: a document of the whole book made before such a change must not be
// shown with the old pixels. The text colors restyle the book, so the document
// is built again. The others are applied to that document, which stays ready.
void fullDocumentPixels()
{
    for (const auto &change :
         { QJsonObject{ { "dark_mode", true } }, QJsonObject{ { "weight_steps", 3 } },
           QJsonObject{ { "ruled_lines", "solid" } },
           QJsonObject{ { "normalize_text_colors", true } } }) {
        EngineDocument model(test::readerFonts());
        openResources(model, pagesBook(), { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
        model.setChapterSlices(6);
        QString error;
        require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
        require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && model.fullDocumentReady() && model.fullDocumentStarted(),
                "The whole book must build beside the chapter");
        require(model.applyAppearance(appearance::Patch(change), {}),
                "The chapter must take the change");
        if (change.contains("normalize_text_colors")) {
            require(!model.fullDocumentReady() && !model.fullDocumentStarted(),
                    "A document for other text colors is neither ready nor started");
            require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
                    "The whole book must build again for the change");
        }
        require(model.fullDocumentReady(), "The whole book must be ready with the changed pixels");
        require(model.setChapterMode(false, appearance::Patch(change), {}, {}, {})
                        && model.bookFraction() < 0,
                "The prepared document must be shown");
        for (auto it = change.begin(); it != change.end(); ++it)
            require(model.state().value(it.key()) == it.value(),
                    "The whole book must have the changed setting");
    }
}

// Repeated chapter jumps must not exhaust the engine document slots.
void manyItemJumps()
{
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    test::BookFiles files;
    QByteArray spine;
    for (int item = 0; item < 60; ++item) {
        QByteArray body = "<h1>Chapter</h1>";
        // Long enough that no spine item shares a unit with the next.
        for (int p = 0; p < 40 + item % 7; ++p)
            body += "<p>" + sentence.repeated(3) + "</p>";
        const auto name = QString("c%1.xhtml").arg(item, 2, 10, QChar('0'));
        files[name] = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Part</title>"
                      "</head><body>"
                + body + "</body></html>";
        spine += "<itemref idref=\"" + name.toUtf8() + "\"/>";
    }
    files = test::publisherPackage("en", "Many", files, spine);
    EngineDocument model(test::readerFonts());
    openResources(model, files, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    model.setChapterSlices(6);
    QString error;
    require(model.showSpineItems(30, 30, &error) && model.go(0), qPrintable(error));
    while (model.refinePageEstimate()) { }
    for (int jump = 0; jump < 120; ++jump) {
        const int item = (jump * 17) % 60;
        require(model.showSpineItems(item, item, &error) && model.go(0),
                qPrintable("A chapter jump failed: " + error));
        require(!model.image(model.page()).isNull(), "The chapter must draw after a jump");
    }
    std::printf("many spine items: repeated jumps passed without exhausting document slots\n");
}

// Reading every part of a book saves exact observations. Reopening at a
// middle position keeps those page numbers while reading on.
void reopenCounted()
{
    const auto files = pagesBook();
    EngineDocument first(test::readerFonts());
    openFiles(first, files, true);
    QString error;
    require(first.showSpineItems(3, 3, &error) && first.go(0), qPrintable(error));
    // Into a later slice of the long chapter.
    for (int turn = 0; turn < 10; ++turn)
        require(first.turnInWindow(1), "The fixture is too short to read on");
    require(Probe::sliceFirst(first) > 0, "The fixture needs a later slice");
    while (first.refinePageEstimate()) { }
    const auto middle = first.pageStart(first.page());
    require(first.showSpineItems(0, 0, &error) && first.go(0), qPrintable(error));
    int turns = 0;
    while (first.turnInWindow(1) && ++turns < 10000) { }
    require(turns < 10000 && first.goTo(middle), "Reading must finish and return to the middle");
    const auto shown = first.roughPages();
    require(!shown.pagesEstimated, "The book must be counted");
    auto saved = first.state();
    PageEstimateRecord record;
    require(PageEstimateRecord::fromJson(saved.value("page_estimate"), &record)
                    && !record.parts.isEmpty() && record.kept.isEmpty(),
            "A counted book saves the parts of its long spine items and no estimate");
    saved["koblaze_first_spine_item"] = 3;
    saved["koblaze_last_spine_item"] = 3;

    EngineDocument model(test::readerFonts());
    model.setChapterSlices(6);
    openResources(model, files, saved);
    auto rough = model.roughPages();
    std::printf("reopened counted: page %d of %d, saved page %d of %d\n", rough.page, rough.pages,
                shown.page, shown.pages);
    require(!rough.pagesEstimated && rough.page == shown.page && rough.pages == shown.pages,
            "A counted book must open with its real page numbers");
    for (int turn = 0; turn < 12; ++turn) {
        require(model.turnInWindow(1), "The fixture is too short to read on");
        const auto next = model.roughPages();
        require(!next.pagesEstimated && next.page == rough.page + 1 && next.pages == shown.pages,
                "Reading on in a counted book must keep its real page numbers");
        rough = next;
        const auto cached = model.state();
        Probe::forgetRecord(model);
        require(model.state() == cached, "A kept record differs from a new one");
    }
    // A damaged part drops only the parts of its spine item.
    auto damaged = saved.value("page_estimate").toObject();
    auto runs = damaged.value("parts").toArray();
    auto run = runs[0].toArray();
    run[2] = -5;
    runs[0] = run;
    damaged["parts"] = runs;
    PageEstimateRecord partial;
    require(PageEstimateRecord::fromJson(damaged, &partial)
                    && partial.parts.size() < record.parts.size() && partial.read == record.read,
            "A damaged part must not drop the rest of the record");
}

// A next slice that other work stops brings the shown slice back with the
// pages that were drawn, so that the waiting turn need not draw them again.
void stoppedNextSliceKeepsImages()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook(), true);
    QString error;
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    int turns = 0;
    while (Probe::visiblePages(model) <= 0 || model.page() < Probe::visiblePages(model)) {
        require(model.turnInWindow(1) && ++turns < 100, "The fixture needs a later slice");
    }
    const int page = model.page();
    model.image(page);
    model.image(page - 1);
    const int cached = model.cachedPages();
    const auto key = model.cachedImageKey(page);
    const int first = Probe::sliceFirst(model);
    for (int budget = 1; budget < 40; budget += 3) {
        int seen = 0;
        model.prepareAhead([&] { return ++seen <= budget; });
        if (Probe::sliceFirst(model) != first)
            break;
        require(model.page() == page && model.cachedPages() == cached
                        && model.cachedImageKey(page) == key,
                "A stopped next slice dropped the drawn pages of the shown slice");
    }
}

// What the page estimate measured in the text does not depend on the layout:
// the whole book and a new text size keep it.
void measurementsKeptAcrossLayouts()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    while (model.refinePageEstimate()) { }
    require(Probe::map(model).allMeasured(), "The chapter must measure the book");
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {}),
            "The whole book must be shown");
    require(Probe::map(model).allMeasured(), "The whole book must keep the measurements");
    require(model.setChapterMode(true, appearance::Patch(qt::object({ { "font_pixels", 30 } })), {},
                                 {}, {}),
            "A new text size must go back to the chapter");
    require(Probe::map(model).allMeasured() && !model.refinePageEstimate(),
            "A new text size must not measure the book again");
}

// The documents that a switch replaces wait for idle time: their teardown
// can write the parsed-book cache.
void retiredUntilIdle()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {}),
            "The whole book must be shown");
    require(Probe::retired(model) == 1, "The chapter must wait for idle time");
    model.releaseRetired();
    require(Probe::retired(model) == 0, "Idle time must release the chapter");
    require(model.setChapterMode(true, appearance::Patch(qt::object({ { "font_pixels", 30 } })), {},
                                 {}, {})
                    && Probe::retired(model) == 1,
            "The whole book must wait for idle time");
    const int first = Probe::windowFirst(model);
    while (Probe::windowFirst(model) == first) {
        model.prepareAhead();
        require(model.turnInWindow(1), "The fixture must cross into a prepared chapter");
    }
    const int freeSlots = ldomDocument::koblazeFreeDocumentSlots();
    model.releaseRetired();
    require(ldomDocument::koblazeFreeDocumentSlots() > freeSlots,
            "Crossing a chapter kept the retired whole book alive through idle time");
    require(Probe::retired(model) == 0 && model.turnInWindow(1),
            "The chapter must read on after the release");
}

// Where each spine item starts in the whole book, from one walk over its
// fragments, is where positionOf() puts the start of each.
void spineItemStartsInOneWalk()
{
    QFile book(QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub");
    require(book.open(QIODevice::ReadOnly), "Cannot read the Type Tester");
    const auto bytes = book.readAll();
    for (const auto &files : { pagesBook(), test::engineBook(false, 6, 20) }) {
        EngineDocument model(test::readerFonts());
        openResources(model, files, { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
        const auto starts = Probe::spineItemStarts(model);
        require(!starts.isEmpty() && starts == Probe::spineItemStartsByLocation(model),
                "The spine items must start where positionOf() puts them");
    }
    EngineDocument tester(test::readerFonts());
    QString error;
    require(tester.open(bytes, { 600, 800 }, {}, &error), qPrintable(error));
    require(Probe::spineItemStarts(tester) == Probe::spineItemStartsByLocation(tester),
            "The spine items of the Type Tester must start where positionOf() puts them");
}

// A book with more spine items than the record holds keeps those nearest to
// the page. The record is made again only in another spine item, and is the
// same as a new one.
void largeWholeBookRecord()
{
    EngineDocument whole(test::readerFonts());
    openResources(whole, test::engineBook(false, PageEstimateRecord::maxRead + 20, 1),
                  { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
    require(whole.pages() > PageEstimateRecord::maxRead, "The fixture needs many spine items");
    const QVector<int> pages{ 0, 1, whole.pages() / 2, whole.pages() / 2 + 1, whole.pages() - 1 };
    // Read on without forgetting: the record is kept between the pages.
    QVector<QJsonValue> kept;
    for (const int page : pages) {
        require(whole.go(page), "Cannot go to a page of the large book");
        kept.append(whole.state().value("page_estimate"));
    }
    for (int i = 0; i < pages.size(); ++i) {
        require(whole.go(pages[i]), "Cannot go to a page of the large book");
        Probe::forgetRecord(whole);
        const auto fresh = whole.state().value("page_estimate");
        PageEstimateRecord record;
        require(PageEstimateRecord::fromJson(fresh, &record)
                        && record.read.size() == PageEstimateRecord::maxRead,
                "A large book keeps the most spine items that a record holds");
        require(kept[i] == fresh, "A kept record of a large book differs from a new one");
    }
}

// A parked build goes on only with room for the documents of the package
// files: a document made without room would share the nodes of another one.
void fullBuildWaitsForRoom()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    require(model.showSpineItems(1, 1) && model.go(0), "Cannot show the long chapter");
    std::vector<std::unique_ptr<ldomDocument>> others;
    while (ldomDocument::koblazeFreeDocumentSlots() > 2)
        others.push_back(std::make_unique<ldomDocument>());
    require(model.prepareFullDocument({}) == Engine::FullDocument::None
                    && !model.fullDocumentStarted() && !model.fullDocumentFailed(),
            "A build without room must wait before starting a worker");
    others.clear();
    parkWholeBook(model);
    Probe::fillSpareUnits(model);
    const auto position = model.position();
    const auto image = model.image(model.page());
    while (ldomDocument::koblazeFreeDocumentSlots() > 0)
        others.push_back(std::make_unique<ldomDocument>());
    // The engine itself refuses a short-lived document without a slot.
    static char xml[] = "<package><metadata/></package>";
    require(!LVParseXMLStream(LVCreateMemoryStream(xml, int(sizeof(xml) - 1), true, LVOM_READ)),
            "A document without a free slot would share another document's nodes");
    require(model.prepareFullDocument({}) == Engine::FullDocument::None
                    && model.fullDocumentStarted() && !model.fullDocumentReady()
                    && ldomDocument::koblazeFreeDocumentSlots() == 2,
            "The parked worker must release both spare units and wait for a third slot");
    require(model.turnInWindow(1) && model.turnInWindow(-1) && model.position() == position
                    && model.image(model.page()) == image,
            "Slot pressure changed the displayed chapter");
    others.clear();
    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {}, {})
                    && model.position() == position && model.image(model.page()) == image,
            "The build must go on once there is room");
}

void finishBeforePublication(EngineDocument &model)
{
    openFiles(model, pagesBook());
    require(model.showSpineItems(1, 1) && model.go(0), "Cannot show the long chapter");
    const auto caller = QThread::currentThreadId();
    int calls = 0;
    const auto idle = [&] { return QThread::currentThreadId() != caller || ++calls == 1; };
    const auto before = model.roughPages();
    require(model.prepareFullDocument(idle) == Engine::FullDocument::Stopped && calls == 2
                    && model.fullDocumentStarted() && !model.fullDocumentReady()
                    && model.roughPages().pagesEstimated == before.pagesEstimated
                    && model.roughPages().pages == before.pages,
            "The finished worker published an estimate after losing idle time");
}

void turnBeforePublication()
{
    EngineDocument model(test::readerFonts());
    finishBeforePublication(model);
    const auto caller = QThread::currentThreadId();
    require(model.turnInWindow(1), "A waiting turn must still use the chapter");
    const auto position = model.position();
    const auto image = model.image(model.page());
    // A cache-only request can accept the finished in-memory document
    // without a disk entry or another worker.
    require(model.prepareFullDocument([&] { return QThread::currentThreadId() == caller; }, true)
                            == Engine::FullDocument::Ready
                    && model.setChapterMode(false, {}, {}) && model.position() == position
                    && model.image(model.page()) == image,
            "Adoption must use the finished build and the new reading position");
}

void reflowBeforePublication()
{
    EngineDocument model(test::readerFonts());
    finishBeforePublication(model);
    const auto position = model.position();
    const appearance::Patch larger(QJsonObject{ { "font_pixels", 36 } });
    require(model.setChapterMode(true, larger, {}, {}, {}) && model.position() == position
                    && !model.fullDocumentStarted() && Probe::retired(model) == 2,
            "The old chapter and unpublished book must wait for idle cleanup");
    const auto slotsBefore = ldomDocument::koblazeFreeDocumentSlots();
    model.releaseRetired();
    require(Probe::retired(model) == 0
                    && ldomDocument::koblazeFreeDocumentSlots() >= slotsBefore + 2
                    && model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, {}, {}) && model.position() == position,
            "The new appearance must release the stale build and adopt a fresh one");
}

// The contents of spine items without a layout point to their starts. A
// read of the XHTML finds the start of the text there, which the book pages
// skip.
void chapterStartsNeedNoRead()
{
    for (const auto &files : { pagesBook(), test::engineBook(false, 6, 20) }) {
        EngineDocument model(test::readerFonts());
        openFiles(model, files);
        int starts = 0;
        for (const auto &chapter : model.chapters()) {
            const int item = spineItemIndex(chapter.position);
            if (item <= 0)
                continue;
            ++starts;
            // A spine item without text has no place: the book pages count
            // it as its start.
            require(Probe::readTextFraction(model, item, chapter.position) <= 0,
                    "The start of an unread spine item must be the start of its text");
        }
        require(starts > 0, "The fixture needs chapters outside the window");
    }
}

// A layout of the whole book saves the real pages of every spine item. The
// book opens in chapter mode with them, also in a later slice of a long
// spine item, and reads on with the page numbers of the whole book.
void reopenWholeBook()
{
    const auto previous = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "6");
    const auto restore = qScopeGuard([previous] {
        if (previous.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previous);
    });
    const auto files = pagesBook();
    EngineDocument chapter(test::readerFonts());
    openFiles(chapter, files, true);
    QString error;
    require(chapter.showSpineItems(3, 3, &error) && chapter.go(0), qPrintable(error));
    for (int turn = 0; turn < 10; ++turn)
        require(chapter.turnInWindow(1), "The fixture is too short to read on");
    require(Probe::sliceFirst(chapter) > 0, "The fixture needs a later slice");
    const auto middle = chapter.pageStart(chapter.page());

    EngineDocument whole(test::readerFonts());
    openResources(whole, files, pageSettings(true));
    QStringList starts;
    for (int page = 0; page < whole.pages(); ++page)
        starts.append(whole.pageStart(page));
    require(whole.goTo(middle) && starts.indexOf(middle) == whole.page(),
            "The page of chapter mode must be a page of the whole book");
    auto saved = whole.state();
    PageEstimateRecord record;
    require(PageEstimateRecord::fromJson(saved.value("page_estimate"), &record) && record.wholeBook
                    && record.read.size() == record.spineItems && record.shown == whole.page() + 1,
            "The whole book must save the pages of every spine item");
    saved["koblaze_first_spine_item"] = 3;
    saved["koblaze_last_spine_item"] = 3;

    // The old EPUB parser could omit images and misread Western text.
    for (const int format : { 25, 26, 27 }) {
        auto prior = record;
        prior.layout = Probe::legacyEstimateLayout(whole, format);
        auto previous = saved;
        previous["page_estimate"] = prior.toJson();
        EngineDocument upgraded(test::readerFonts());
        upgraded.setChapterSlices(6);
        openResources(upgraded, files, previous);
        require(upgraded.roughPages().pagesEstimated,
                "Incompatible EPUB counts were treated as exact");
        require(upgraded.state().value("position") == saved.value("position"),
                "Discarding incompatible EPUB counts lost the reading position");
    }

    {
        // The old parser could count a blank page before a leading illustration.
        // Its layout key did not include the parser format.
        auto legacy = saved;
        record.layout = Probe::legacyEstimateLayout(whole);
        ++record.read[0];
        ++record.shown;
        legacy["page_estimate"] = record.toJson();
        EngineDocument upgraded(test::readerFonts());
        upgraded.setChapterSlices(6);
        openResources(upgraded, files, legacy);
        require(upgraded.state().value("position") == saved.value("position"),
                "Discarding old page counts must keep the saved passage");
        require(upgraded.roughPages().pagesEstimated,
                "The old parser's page counts must not reopen as exact");
        require(upgraded.prepareFullDocument({}) == Engine::FullDocument::Ready
                        && upgraded.setChapterMode(false, appearance::Patch(QJsonObject{}), {}, {},
                                                   {}),
                "Hybrid must prepare and adopt the new layout");
        require(upgraded.page() == whole.page() && upgraded.pages() == whole.pages()
                        && upgraded.pageStart(upgraded.page()) == middle,
                "Hybrid must recover the current page numbers at the saved passage");
    }

    EngineDocument model(test::readerFonts());
    model.setChapterSlices(6);
    openResources(model, files, saved);
    require(Probe::sliceFirst(model) > 0, "The book must open in a later slice");
    auto rough = model.roughPages();
    std::printf("reopened whole book: page %d of %d, whole book page %d of %d\n", rough.page,
                rough.pages, whole.page() + 1, whole.pages());
    require(!rough.pagesEstimated && rough.page == whole.page() + 1 && rough.pages == whole.pages(),
            "The book must open with the pages of the whole book");
    for (int turn = 0; turn < 12; ++turn) {
        require(model.turnInWindow(1), "The fixture is too short to read on");
        rough = model.roughPages();
        const int page = starts.indexOf(model.pageStart(model.page()));
        require(page >= 0 && !rough.pagesEstimated && rough.page == page + 1
                        && rough.pages == whole.pages(),
                "Reading on must keep the pages of the whole book");
    }
}

// The first complete estimate stays while the reader reads. A spine item
// that gets its real pages later moves neither the page number nor the
// total. Only a book with the real pages of every spine item replaces it.
void laterCounted()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    while (model.refinePageEstimate()) { }
    QString error;
    // Into the middle chapter without reading the chapters before it.
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    const auto first = model.roughPages();
    auto &map = Probe::editMap(model);
    require(first.pages > 0 && first.pagesEstimated, "The estimate must give a total");
    const int estimate = qRound(map.itemPages(1));
    require(estimate > 12, "The long chapter is too short");

    // More real pages for an earlier chapter, then fewer.
    require(model.turnInWindow(1), "The fixture is too short to read on");
    auto rough = model.roughPages();
    require(rough.page == first.page + 1 && rough.pages == first.pages,
            "A forward turn adds one page and keeps the total");
    map.observe(1, 0, 1, 1, estimate + 8);
    require(model.roughPages().page == rough.page && model.roughPages().pages == first.pages,
            "A larger count of an earlier chapter moved the numbers");
    map.observe(1, 0, 1, 1, estimate - 8);
    require(model.roughPages().page == rough.page && model.roughPages().pages == first.pages,
            "A smaller count of an earlier chapter moved the numbers");

    // To the end of the book: the total stays, and the page never goes
    // back nor passes it.
    int turns = 0;
    while (model.turnInWindow(1)) {
        const auto next = model.roughPages();
        require(next.pages == first.pages, "The total moved while reading");
        require(next.page >= rough.page && next.page <= next.pages,
                "The page went back or passed the total");
        rough = next;
        ++turns;
    }
    require(turns > 20 && rough.pagesEstimated, "The fixture must end before the book is counted");
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    const auto jumped = model.roughPages();
    std::printf("kept estimate: page %d of %d at the chapter, %d of %d at the end\n", jumped.page,
                jumped.pages, rough.page, rough.pages);
    require(jumped.page == first.page && jumped.pages == first.pages,
            "The same place must show the same numbers again");
}

// Until every spine item is measured or counted, there is no page number
// and no total: the reader shows percentages. The percent comes from the
// bytes of the whole book. The values of the spine item stay.
void hiddenUntilComplete()
{
    EngineDocument model(test::readerFonts());
    openFiles(model, pagesBook());
    QString error;
    require(model.showSpineItems(3, 3, &error) && model.go(0), qPrintable(error));
    const auto rough = model.roughPages();
    require(!Probe::map(model).complete(), "The map must not be complete yet");
    require(rough.page == 0 && rough.pages == 0, "A page number before the map is complete");
    require(rough.itemPage == 1 && rough.itemPages > 0, "The spine item keeps its pages");
    const auto bytes = Probe::spineBytes(model);
    qint64 before = 0, total = 0;
    for (int i = 0; i < bytes.size(); ++i) {
        total += bytes[i];
        before += i < 3 ? bytes[i] : 0;
    }
    require(std::fabs(model.bookFraction() - double(before) / total) < 1e-9,
            "The percent at a spine item start is the bytes before it");
    int steps = 0;
    while (model.refinePageEstimate()) {
        ++steps;
        const auto now = model.roughPages();
        require(now.pages == 0 || Probe::map(model).complete(),
                "A total was shown before the map was complete");
    }
    const auto measured = model.roughPages();
    require(steps > 0 && measured.page > 0 && measured.pages >= measured.page,
            "The page number comes once every spine item is measured");
}

// The page map of a spine item read in slices that are longer than the
// nominal slice size: before a slice start that the observed slices reach,
// the pages are their real pages, without the empty ends of slices that the
// observed ones do not have.
void slicedItem(const PageEstimateLayout &layout)
{
    QByteArray body;
    const QByteArray sentence =
            "The reader turns the page and the text goes on without a break in it. ";
    for (int i = 0; i < 400; ++i)
        body += "<p>" + sentence.repeated(3) + "</p>";
    const auto item = measurePageEstimate("<html><body>" + body + "</body></html>");
    const int characters = item.characters, slice = characters / 12;
    PageMap map;
    map.reset({ 1000, 200000 });
    map.setLayout(layout, slice);
    map.setMeasured(0, measurePageEstimate("<body><p>Cover</p></body>"));
    map.setMeasured(1, item);
    map.observe(0, 0, 1, 1, 1);
    // Slices a third longer than the nominal size, as cutSlice() makes them.
    int first = 0, pages = 0;
    for (int part = 0; part < 6; ++part) {
        const int last = first + slice * 4 / 3;
        const int partPages = 7 + part % 2;
        map.observe(1, first, last, characters, partPages);
        pages += partPages;
        first = last;
        require(std::fabs(map.pagesBefore(1, first, characters) - pages) < 1e-9,
                "Before a slice start the observed slices count with their real pages");
        require(std::fabs(map.pagesBefore(1) - 1) < 1e-9, "The cover counts with its page");
    }
}

void chapterMode(const QByteArray &bytes)
{
    const Page page;
    for (const bool measure : { true, false }) {
        int slicePages = 0;
        const auto pages = readForward(bytes, page, measure, &slicePages);
        require(slicePages <= 12, "A slice has too many pages");
        const int turned = pages.size();
        for (int i = 0; i < turned; ++i) {
            // While the total is an estimate, it stays as it is and the page
            // never goes back. A counted book shows the real page. Without
            // measuring there is no number until the last spine item is
            // counted.
            if (pages[i].page > 0 && !pages[i].pagesEstimated)
                require(pages[i].page == i + 1, "A counted book shows the page that was turned");
            else if (pages[i].page > 0)
                require(pages[i].pages == pages.first().pages
                                && (i == 0 || pages[i].page >= pages[i - 1].page),
                        "The estimate moved while reading");
            else
                require(!measure && pages[i].pages == 0, "A page number has no total");
            require(pages[i].page <= pages[i].pages, "The page is never after the total");
            require(pages[i].itemPage >= 1 && pages[i].itemPage <= pages[i].itemPages,
                    "The page in the spine item is inside it");
        }
        if (measure)
            require(pages.first().page == 1, "Measured first, the first page has its number");
        std::printf("chapter mode (%s): %d pages turned, last page %d of %d, first total %d\n",
                    measure ? "measured" : "not measured", turned, pages.last().page,
                    pages.last().pages, pages.first().pages);
        require(pages.last().page == turned && pages.last().pages == turned
                        && !pages.last().pagesEstimated,
                "At the end the page and the total are the pages turned, and not estimated");
        if (measure)
            require(std::abs(pages.first().pages - turned) <= turned / 5,
                    "The first total is too far from the pages turned");
        const auto again = readForward(bytes, page, measure, &slicePages);
        require(again.size() == pages.size(), "Reading again turns the same pages");
        for (int i = 0; i < pages.size(); ++i)
            require(again[i].page == pages[i].page && again[i].pages == pages[i].pages,
                    "Reading again gives the same rough pages");
    }
}

// Sets how the books that follow open, and gives the choice back to the
// environment at the end of the scope.
class ChapterModeScope
{
public:
    explicit ChapterModeScope(bool chapters) { setChapterModeOverride(chapters ? 1 : 0); }

    ~ChapterModeScope() { setChapterModeOverride(-1); }

    ChapterModeScope(const ChapterModeScope &) = delete;
    ChapterModeScope &operator=(const ChapterModeScope &) = delete;
};

// The chapter mode survey of one book: what a reader sees in chapter mode,
// compared with a layout of the whole book on a six-inch page. It is the
// acceptance check for the rough page numbers; doc/engines/page-estimate.md
// describes how to run it on a folder of books.
//
// The book is read forward page by page from the start, as the reader does,
// with the work ahead after each turn. In the mode `measured` the background
// measuring finishes right after the open, in `unmeasured` it never runs.
// Then the book opens at the page that the whole-book layout has at 5, 20
// and 50 percent (`jump-measured` and `jump-unmeasured`).
//
// Each checkpoint prints one CSV row that starts with "C," and has these
// fields: book, spine items, real total, mode, checkpoint in percent, pages
// turned, spine item, shown page, real page, page error in pages and in
// percent of the book, shown total, total error in percent, shown and real
// page in the spine item, shown and real pages of the spine item, whether
// the total and the spine item pages are estimated, forward turns so far
// that kept or lowered the shown page, page reports so far before the map
// was complete, the shown book fraction in percent and its error in percent
// of the book, whether the map is complete, measuring steps, ms to measure,
// ms to open in chapter mode, ms to open as a whole, ms of reading, counted
// spine items, the counted spine items whose pages differ from the whole
// layout, and the first spine items that are not counted, as item:pages.
// Page values are 0 where none is shown. A row that starts with "D," names
// a forward turn that did not add to the shown page, and one that starts
// with "F," a book that cannot be opened.
void chapterSurvey(const QString &path)
{
    Page page;
    page.font = 32;
    page.margin = 48;
    page.viewport = { 1072, 1448 };
    const QString name = QFileInfo(path).completeBaseName().replace(',', ' ');
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        std::printf("F,%s,read\n", qPrintable(name));
        return;
    }
    const auto bytes = file.readAll();
    QString error;
    QElapsedTimer timer;

    // The truth: the total and the first page of each spine item.
    EngineDocument whole(test::readerFonts());
    qint64 wholeMs = 0;
    {
        const ChapterModeScope scope(false);
        timer.start();
        const bool opened = whole.open(bytes, page.viewport, page.settings(), &error);
        wholeMs = timer.elapsed();
        if (!opened || whole.pages() <= 0) {
            std::printf("F,%s,whole open: %s\n", qPrintable(name),
                        qPrintable(error.simplified().replace(',', ' ')));
            return;
        }
    }
    const int total = whole.pages();
    const auto items = Probe::items(whole);
    QStringList startPositions;
    for (const auto &href : items) {
        Location location;
        location.href = href;
        startPositions.append(whole.positionOf(location));
    }
    const auto startPages = whole.pagesOf(startPositions);
    // A spine item without a page starts where the next one starts.
    QVector<int> starts;
    for (int i = startPages.size() - 1; i >= 0; --i)
        starts.prepend(startPages[i] >= 0 ? startPages[i] : (starts.isEmpty() ? total : starts[0]));
    const auto realItemPages = [&](int item) {
        if (item < 0 || item >= starts.size())
            return -1;
        return (item + 1 < starts.size() ? starts[item + 1] : total) - starts[item];
    };

    struct Counts
    {
        int backward = 0, early = 0, steps = 0;
        qint64 measureMs = -1, openMs = 0, readMs = 0;
    };

    const auto row = [&](EngineDocument &model, const Engine::RoughPages &rough, const char *mode,
                         const char *checkpoint, int turned, const Counts &counts) {
        const auto position = model.position();
        const int realPage = whole.pagesOf({ position }).value(0, -1) + 1;
        const int item = model.spineItemOf(position);
        const int realItemPage =
                realPage > 0 && item >= 0 && item < starts.size() ? realPage - starts[item] : 0;
        const auto &map = Probe::map(model);
        const auto counted = map.completeItems();
        int differ = 0;
        for (auto it = counted.cbegin(); it != counted.cend(); ++it)
            differ += it.value() != realItemPages(it.key());
        QStringList missing;
        for (int i = 0; i < items.size() && missing.size() < 8; ++i) {
            if (!counted.contains(i))
                missing.append(QString("%1:%2").arg(i).arg(realItemPages(i)));
        }
        const bool shown = rough.page > 0 && realPage > 0;
        const double fraction = 100 * model.bookFraction();
        std::printf("C,%s,%d,%d,%s,%s,%d,%d,%d,%d,%d,%.3f,%d,%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,"
                    "%.3f,%d,%d,%lld,%lld,%lld,%lld,%d,%d,%s\n",
                    qPrintable(name), int(items.size()), total, mode, checkpoint, turned, item,
                    rough.page, realPage, shown ? rough.page - realPage : 0,
                    shown ? 100.0 * (rough.page - realPage) / total : 0.0, rough.pages,
                    rough.pages > 0 ? 100.0 * (rough.pages - total) / total : 0.0, rough.itemPage,
                    realItemPage, rough.itemPages, realItemPages(item), int(rough.pagesEstimated),
                    int(rough.itemPagesEstimated), counts.backward, counts.early, fraction,
                    realPage > 0 ? fraction - 100.0 * realPage / total : 0.0, int(map.complete()),
                    counts.steps, (long long)counts.measureMs, (long long)counts.openMs,
                    (long long)wholeMs, (long long)counts.readMs, int(counted.size()), differ,
                    qPrintable(missing.join(';')));
        std::fflush(stdout);
    };
    const auto open = [&](EngineDocument &model, const QJsonObject &settings, Counts *counts) {
        const ChapterModeScope scope(true);
        timer.restart();
        const bool opened = model.open(bytes, page.viewport, settings, &error);
        counts->openMs = timer.elapsed();
        if (!opened || model.pages() <= 0) {
            std::printf("F,%s,chapter open: %s\n", qPrintable(name),
                        qPrintable(error.simplified().replace(',', ' ')));
            return false;
        }
        return true;
    };
    const auto measure = [&](EngineDocument &model, Counts *counts) {
        timer.restart();
        while (model.refinePageEstimate())
            ++counts->steps;
        counts->measureMs = timer.elapsed();
    };

    for (const bool measured : { false, true }) {
        EngineDocument model(test::readerFonts());
        Counts counts;
        if (!open(model, page.settings(), &counts))
            return;
        if (measured)
            measure(model, &counts);
        const char *mode = measured ? "measured" : "unmeasured";

        const struct
        {
            double fraction;
            const char *name;
        } checkpoints[] = { { 0.05, "5" }, { 0.2, "20" }, { 0.5, "50" } };

        int next = 0, turned = 1;
        auto rough = model.roughPages();
        QElapsedTimer read;
        read.start();
        row(model, rough, mode, "0", turned, counts);
        for (;;) {
            model.prepareAhead();
            if (!model.turnInWindow(1))
                break;
            ++turned;
            const auto now = model.roughPages();
            if (now.pages > 0 && !Probe::map(model).complete())
                ++counts.early;
            if (now.page > 0 && rough.page > 0 && now.page <= rough.page) {
                ++counts.backward;
                std::printf("D,%s,%s,%d,%d,%d\n", qPrintable(name), mode, turned, rough.page,
                            now.page);
            }
            rough = now;
            if (next < 3 && turned >= checkpoints[next].fraction * total) {
                counts.readMs = read.elapsed();
                row(model, rough, mode, checkpoints[next].name, turned, counts);
                ++next;
            }
        }
        counts.readMs = read.elapsed();
        row(model, rough, mode, "100", turned, counts);
    }

    for (const double fraction : { 0.05, 0.2, 0.5 }) {
        if (!whole.go(qBound(0, int(fraction * total), total - 1)))
            continue;
        auto settings = page.settings();
        settings["position"] = whole.position();
        const auto checkpoint = QByteArray::number(int(fraction * 100));
        for (const bool measured : { false, true }) {
            EngineDocument model(test::readerFonts());
            Counts counts;
            if (!open(model, settings, &counts))
                return;
            if (measured)
                measure(model, &counts);
            const auto rough = model.roughPages();
            counts.early = rough.pages > 0 && !Probe::map(model).complete();
            row(model, rough, measured ? "jump-measured" : "jump-unmeasured",
                checkpoint.constData(), 1, counts);
        }
    }
}
#endif
} // namespace

// The layout progress only goes forward within one layout: estimate work
// that resumes after the build has passed it does not pull it back.
void layoutProgressForward()
{
    using namespace kobalt;
    LayoutProgress progress;
    progress.setEstimateProgress(5, 10);
    require(progress.percent() == 7 && !progress.estimateComplete(),
            "Partial estimate progress was not recorded");
    progress.setBuildProgress(75);
    require(progress.percent() == 78 && !progress.estimateComplete(),
            "Build progress changed whether the estimate was complete");
    progress.setEstimateProgress(10, 10);
    require(progress.percent() == 78 && progress.estimateComplete(),
            "Finished estimate did not preserve the published build progress");
    progress.setBuildProgress(50);
    require(progress.percent() == 78, "An earlier build slice moved the progress back");
    progress.setBuildProgress(99);
    require(progress.percent() == 99, "An unfinished whole book showed completion");
    progress.setBuildProgress(100);
    require(progress.percent() == 100, "A ready whole book did not show completion");
    LayoutProgress other;
    other.reset();
    require(progress.percent() == 100, "Opening a second reader reset the first");
    progress.reset();
    require(progress.percent() == 0 && !progress.estimateComplete(),
            "A new layout kept the old progress");
}

static void lazyChapterFragments()
{
    auto files = test::publisherPackage(
            "en", "TOC fragments",
            { { "first.xhtml",
                test::publisherHtml(
                        "<p id='start'>First target.</p><p id='start'>Last duplicate.</p>"
                        "<p id='end'>Exclusive end.</p>")
                        + "<broken" },
              { "second.xhtml", test::publisherHtml("<p id='other'>Another chapter.</p>") },
              { "third.xhtml",
                test::publisherHtml("<section xmlns:b='http://www.idpf.org/2007/op&#115;' "
                                    "b:type='bodymatter' id='body'><p>Body text.</p></section>") },
              { "nav.xhtml",
                test::publisherHtml("<nav epub:type='toc'><ol>"
                                    "<li><a href='first.xhtml#start'>Start</a></li>"
                                    "<li><a href='first.xhtml#end'>End</a></li>"
                                    "<li><a href='second.xhtml#other'>Other</a></li>"
                                    "<li><a href='third.xhtml#body'>Body</a></li>"
                                    "<li><a href='first.xhtml'>Beginning</a></li>"
                                    "</ol></nav>") } },
            "<itemref idref='first.xhtml'/><itemref idref='second.xhtml'/>"
            "<itemref idref='third.xhtml'/>");
    files["book.opf"].replace("id=\"nav.xhtml\"", "id=\"nav.xhtml\" properties=\"nav\"");
    files["third.xhtml"].replace(" xmlns:epub=\"http://www.idpf.org/2007/ops\"", "");
    const auto sizes = kobalt::test::resourceSizes(files);
    std::atomic_bool unavailable{ false };
    auto resources = std::make_shared<ResourceCache>(
            files.keys(),
            [&](const QString &name, const ResourceCache::Sink &sink, QString *error) {
                if (unavailable.load() && name == "first.xhtml") {
                    *error = "Temporary chapter read failure";
                    return false;
                }
                const auto bytes = files.value(name);
                return sink(bytes.constData(), bytes.size());
            },
            std::make_shared<std::atomic_bool>(false));
    EngineDocument model(test::readerFonts());
    model.setDocumentCache({}, "book", {}, 0);
    QString error;
    require(model.openResources(resources, sizes, { 600, 800 },
                                { { "koblaze_first_spine_item", -1 } }, &error),
            qPrintable(error));
    const QString body = "/body/DocFragment[3]/body[1]/section[1]";
    require(model.mainTextHints().first == body && !Probe::fragmentsPending(model, "third.xhtml"),
            "A prefixed type with an escaped namespace was deferred");
    require(Probe::fragmentsPending(model, "first.xhtml")
                    && Probe::fragmentsPending(model, "second.xhtml"),
            "Opening scanned TOC fragments without semantic boundaries");
    const QString first = "/body/DocFragment[1]/body[1]/p[2]";
    const QString after = "/body/DocFragment[1]/body[1]/p[3]";
    const QJsonObject marks{ { "start", QJsonObject{ { "index", 0 }, { "title", "Start" } } },
                             { "end", QJsonObject{ { "anchor", after } } } };
    model.mainTextMarks = marks;
    resources->releaseBytes();
    unavailable = true;
    ReaderFrame frame;
    captureChapters(frame, model);
    require(model.mainTextMarks == marks && frame.state.value("main_text_marks").toObject() == marks
                    && Probe::fragmentsPending(model, "first.xhtml"),
            "A temporary read failure removed saved marks or consumed the pending fragments");
    const auto chapterActionMarks = QJsonObject{ { "start", QJsonObject{ { "anchor", first } } },
                                                 { "end", QJsonObject{ { "anchor", after } } } };
    {
        const auto session = Probe::chapterActionSession(model, chapterActionMarks);
        const auto startOffered = [&] {
            QEventLoop completed;
            QTimer deadline;
            deadline.setSingleShot(true);
            QObject::connect(&deadline, &QTimer::timeout, &completed, &QEventLoop::quit);
            bool returned = false, offered = false;
            session->chapterBoundaryActions(4, [&](const auto &actions) {
                returned = true;
                offered = std::any_of(actions.cbegin(), actions.cend(), [](const auto &action) {
                    return action.start && !action.reset;
                });
                completed.quit();
            });
            deadline.start(5000);
            completed.exec();
            require(returned, "Chapter actions did not return");
            return offered;
        };
        require(!startOffered() && session->mainTextMarks() == chapterActionMarks,
                "A start action could discard an unreadable end bound");
        unavailable = false;
        require(startOffered() && session->mainTextMarks() == chapterActionMarks,
                "A start action was not offered again after the fragment became readable");
    }
    model.mainTextMarks = marks;
    unavailable = false;
    require(model.validMainTextRange(first, after) && !model.validMainTextRange(after, first),
            "A deferred same-spine range lost source order");
    require(!Probe::fragmentsPending(model, "first.xhtml")
                    && Probe::fragmentsPending(model, "second.xhtml"),
            "Checking one range resolved an unrelated chapter");
    const auto links = model.chapters();
    require(links.size() == 5 && model.chapterBoundaryPosition(links, 0) == first
                    && model.chapterBoundaryPosition(links, 1) == after
                    && model.chapterBoundaryPosition(links, 3) == body,
            "Deferring TOC fragments changed duplicate IDs or anchors before malformed XML");
    {
        EngineDocument reopened(test::readerFonts());
        reopened.setDocumentCache({}, "book", {}, 0);
        const QJsonObject saved{ { "koblaze_first_spine_item", -1 },
                                 { "main_text_hints", model.mainTextHintRecord() } };
        require(reopened.openResources(resources->fresh(), sizes, { 600, 800 }, saved, &error),
                qPrintable(error));
        require(reopened.mainTextHints().first == body
                        && !Probe::fragmentsPending(reopened, "second.xhtml"),
                "Restoring boundaries read the TOC fragment index");
        require(reopened.validMainTextRange(first, after)
                        && !reopened.validMainTextRange(after, first)
                        && reopened.chapterBoundaryPosition(reopened.chapters(), 0) == first
                        && Probe::fragmentsPending(reopened, "second.xhtml"),
                "Restored boundaries lost lazy chapter marks or source order");
    }
    require(model.setChapterMode(true, {}, {}) && Probe::fragmentsPending(model, "second.xhtml")
                    && !Probe::fragmentsPending(model, "first.xhtml"),
            "Chapter mode lost the resolved or pending TOC fragments");
    require(model.chapterBoundaryPosition(links, 2) == "/body/DocFragment[2]/body[1]/p[1]"
                    && !Probe::fragmentsPending(model, "second.xhtml"),
            "Requesting a chapter did not resolve its exact source fragment");
    captureChapters(frame, model);
    require(model.mainTextMarks.value("start").toObject().value("anchor").toString() == first
                    && model.mainTextMarks.value("end").toObject().value("anchor").toString()
                            == after,
            "Retrying a temporary read failure did not restore the saved range");
}

static void spineSubscripts()
{
    const auto check = [](const QString &path, int item, bool atStart) {
        bool start = !atStart;
        require(spineItemIndex(path, &start) == item && start == atStart,
                "Spine subscript or fragment start changed");
    };
    check(QStringLiteral("/body"), -1, false);
    check(QStringLiteral("/body/DocFragment"), 0, true);
    check(QStringLiteral("/body[1]/DocFragment[0024].0"), 23, true);
    check(QStringLiteral("/DocFragment[3]/body/DocFragment[7]"), 2, false);
    check(QStringLiteral("/DocFragment[0]"), 0, true);
    check(QStringLiteral("/DocFragment[2147483648].0"), 0, true);
    check(QStringLiteral("/DocFragment[+2]"), 0, false);
    check(QStringLiteral("/DocFragment[2"), 0, false);
}

// One chapter that cannot be read must not keep healthy chapters closed.
void unreadableChapter()
{
    auto files = pagesBook();
    const auto damaged = std::make_shared<QString>();
    const auto sizes = kobalt::test::resourceSizes(files);
    auto source = std::make_shared<ResourceCache>(
            files.keys(),
            ResourceCache::Loader([files, damaged](const QString &name,
                                                   const ResourceCache::Sink &sink, QString *) {
                const auto bytes = files.value(name);
                return name != *damaged && sink(bytes.constData(), bytes.size());
            }),
            std::make_shared<std::atomic_bool>(false));
    EngineDocument model(test::readerFonts());
    // The reader opens chapters in slices, next to the shown document.
    model.setChapterSlices(6);
    QString error;
    auto settings = pageSettings(true);
    settings["koblaze_first_spine_item"] = 0;
    settings["koblaze_last_spine_item"] = 0;
    require(model.openResources(source, sizes, { 600, 800 }, settings, &error), qPrintable(error));
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    *damaged = QStringLiteral("long.xhtml");
    require(!model.showSpineItems(1, 1, &error), "The damaged chapter cannot open");
    error.clear();
    require(model.showSpineItems(2, 2, &error) && model.go(0),
            qPrintable("A healthy chapter does not open after a failed read: " + error));
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    spineSubscripts();
    unreadableChapter();
    layoutProgressForward();
#if __has_include(<koblaze.h>)
    if (argc > 2 && QByteArray(argv[1]) == "--chapter") {
        chapterSurvey(QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    // KOBALT_HANDOFF_BOOK names an EPUB for the handoff walk alone.
    if (const auto other = qEnvironmentVariable("KOBALT_HANDOFF_BOOK"); !other.isEmpty()) {
        QFile book(other);
        require(book.open(QIODevice::ReadOnly), "Cannot read KOBALT_HANDOFF_BOOK");
        if (qEnvironmentVariableIsSet("KOBALT_HANDOFF_JUSTIFY"))
            handoffWalk(book.readAll(), 0, { 600, 800 },
                        { { "font_pixels", 28 },
                          { "line_spacing_version", 1 },
                          { "text_alignment", "justify" },
                          { "hyphenation", "off" } });
        else
            handoffWalk(book.readAll());
        return 0;
    }
#endif
    if (argc > 1) {
        QStringList options;
        for (int i = 2; i < argc; ++i)
            options.append(QString::fromLocal8Bit(argv[i]));
        survey(QString::fromLocal8Bit(argv[1]), options);
        return 0;
    }
#if __has_include(<koblaze.h>)
    const auto walkFixture = [](const char *name, int slicePages) {
        QFile file(QStringLiteral(KOBALT_TEST_FIXTURES) + '/' + QLatin1String(name));
        require(file.open(QIODevice::ReadOnly), "Cannot open mixed-layout regression book");
        handoffWalk(file.readAll(), slicePages);
    };
    walkFixture("overflowing-float-bookmarks.epub", 3);
    walkFixture("heading-after-floats.epub", 1);
    flexRowHandoff();
    QFile titleStack(QStringLiteral(KOBALT_TEST_FIXTURES) + "/large-type-flex-column.epub");
    require(titleStack.open(QIODevice::ReadOnly), "Open the centered title stack");
    const int previousPpi = readingPpi.exchange(96);
    handoffWalk(titleStack.readAll(), 2, { 320, 360 },
                { { "font_pixels", 40 },
                  { "margin_pixels", 8 },
                  { "top_margin_pixels", 4 },
                  { "bottom_margin_pixels", 4 },
                  { "text_alignment", "publisher" } });
    readingPpi.store(previousPpi);
    hiddenHeadingOnChapterReflow();
    hiddenHeadingAtHandoff({ 1072, 758 });
    hiddenHeadingAtHandoff({ 600, 800 });
#endif
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("Amstelvar.ttf");
        require(QFile::copy(QStringLiteral(KOBALT_TEST_FIXTURES) + "/AmstelvarAlpha-VF.ttf", path),
                "Cannot copy the estimate test font");
        auto inputs = test::readerFonts();
        inputs.sources.sideloadDirectories = QStringList{ directory.path() };
        const auto layout = [&] {
            EngineDocument model(inputs);
            return ReaderLocationProbe::estimateLayout(model);
        };
        const auto before = layout();
        require(layout() == before, "Reopening with the same font changed the layout key");
        QFile font(path);
        require(font.open(QIODevice::Append) && font.write("x", 1) == 1,
                "Cannot change the estimate test font");
        font.close();
        const auto extended = layout();
        require(extended != before, "Replacing a font under the same family kept the layout key");

        // Change only the last byte, beyond the first read block. Discovery can
        // reuse the same metadata, but the saved page counts must expire.
        const auto stamp = fontDiscoveryStamp(inputs.sources);
        const auto modified = QFileInfo(path).lastModified();
        require(font.open(QIODevice::ReadWrite) && font.seek(font.size() - 1)
                        && font.write("y", 1) == 1 && font.flush()
                        && font.setFileTime(modified, QFileDevice::FileModificationTime),
                "Cannot replace the estimate font without changing its size or timestamp");
        font.close();
        require(fontDiscoveryStamp(inputs.sources) == stamp, "Font metadata changed");
        require(layout() != extended, "A same-size font edit kept the layout key");
    }
    offscreenRangeEnd();
    splitTextEstimate();
    selectionAcrossSliceAfterReflow();
    savedPlaceOutsideOpeningWindow();
    parkedBookLanguage();
    returnToEvictedBookmark();
    reopenAfterWholeBookPreparation();
    nestedSliceHonorsCancellation();
    blocks();
    batchedTextFractions();
    QFile file(QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub");
    require(file.open(QIODevice::ReadOnly), "Cannot read the book fixture");
    const auto bytes = file.readAll();
    const Page page;
    const auto book = load("trevelyans-type-tester", bytes, page);
    require(book.items.size() > 1 && book.pages > 0, "The fixture must have several spine items");
    for (const auto &item : book.items)
        require(item.parsed, "Every spine item of the fixture must parse");
    map(book, page.layout());
    unmeasured(page.layout());
    overlappingParts(page.layout());
    emptyMeasured(page.layout());
    record();
#if __has_include(<koblaze.h>)
    pageFormattingWarnings();
    slicedItem(page.layout());
    openObserved();
    interruptedChapterPlace();
    sharedBookText();
    forwardPages();
    laterCounted();
    chaptersMeasuredInIdle();
    reopenCounted();
    reopenWholeBook();
    chapterStartsNeedNoRead();
    fullBuildWaitsForRoom();
    turnBeforePublication();
    reflowBeforePublication();
    spineItemStartsInOneWalk();
    largeWholeBookRecord();
    retiredUntilIdle();
    measurementsKeptAcrossLayouts();
    stoppedNextSliceKeepsImages();
    manyItemJumps();
    fullDocument();
    fullDocumentKeepsPublisherFonts();
    parkedPublisherFonts();
    parkedVariableFont();
    parkedQuoteLevels();
    fullDocumentPixels();
    fullDocumentFromCache(bytes);
    wordCountsInCache(bytes);
    documentCacheInSteps(bytes);
    abandonedOpenedDocument(bytes);
    // KOBALT_PARKED_BOOK names another EPUB for the same check, for a book
    // that is not a fixture.
    if (const auto other = qEnvironmentVariable("KOBALT_PARKED_BOOK"); !other.isEmpty()) {
        QFile book(other);
        require(book.open(QIODevice::ReadOnly), "Cannot read KOBALT_PARKED_BOOK");
        const auto text = book.readAll();
        parkedFullDocument(
                [&](EngineDocument &model) {
                    QString error;
                    require(model.open(text, QSize(600, 800),
                                       { { "font_pixels", 28 }, { "line_spacing_version", 1 } },
                                       &error),
                            qPrintable(error));
                },
                1, "KOBALT_PARKED_BOOK", 199);
        // The same with a cache folder: a large book then moves parts of
        // itself to its cache file during the build, and the build can
        // park between two of those parts.
        QTemporaryDir cacheRoot;
        require(cacheRoot.isValid(), "Cannot create a document cache directory");
        const auto directory = cacheRoot.path() + "/.cache";
        parkedFullDocument(
                [&](EngineDocument &model) {
                    QString error;
                    require(model.open(text, QSize(600, 800),
                                       { { "font_pixels", 28 }, { "line_spacing_version", 1 } },
                                       &error),
                            qPrintable(error));
                },
                1, "KOBALT_PARKED_BOOK with a cache folder", 199,
                [&](EngineDocument &model) {
                    QString error;
                    setChapterModeOverride(1);
                    model.setDocumentCache(directory, QByteArray(64, 'e'), "parked-test",
                                           text.size());
                    const bool opened = model.open(
                            text, QSize(600, 800),
                            { { "font_pixels", 28 }, { "line_spacing_version", 1 } }, &error);
                    setChapterModeOverride(-1);
                    require(opened && model.bookFraction() >= 0, qPrintable(error));
                });
        const auto files = QDir(directory).entryList({ "*.cr3" }, QDir::Files);
        std::printf("cache files after the build: %d\n", int(files.size()));
    }
    parkedFullDocument(
            [](EngineDocument &model) {
                openResources(model, pagesBook(),
                              { { "font_pixels", 28 }, { "line_spacing_version", 1 } });
            },
            3, "pages book");
    parkedFullDocument(
            [&](EngineDocument &model) {
                QString error;
                require(model.open(bytes, Page().viewport, Page().settings(), &error),
                        qPrintable(error));
            },
            1, "type tester");
    hiddenUntilComplete();
    chapterMode(bytes);
    reopen(bytes);
    observations();
    emptyItem();
    emptyFirstItems();
    laterSlice();
    exactPagesAfterAppearanceChange();
    normalizedSearchRanges();
    searchLongItem();
    searchSplitWords();
    keptObservations();
    jumpPastForcedEnd();
    searchAfterEarlyDetails();
    searchKeepsCountedPages();
    reopenAfterTurnBack();
#endif
    // The chapter action uses the engine worker, which stops when the app quits.
    qt::later(0, &app, [&] {
        lazyChapterFragments();
        std::printf("PASS: page estimate measurement, map, saved record and chapter mode pages\n");
        app.quit();
    });
    return app.exec();
}
