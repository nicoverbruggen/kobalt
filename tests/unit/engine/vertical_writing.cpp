#include "reader_inputs.h"
#include "check.h"
#include "epub_fixture.h"
#include "engine/blaze/adapter/engine_document.h"
#include <lvfntman.h>
#include <QGuiApplication>
#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtEndian>
#include <algorithm>
#include <cstdio>
#include "engine/blaze/extensions/vertical/lvfntman_vert_buffer.h"
#include "engine/blaze/extensions/vertical/lvtextfm_vert_diag.h"

#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/extensions/vertical/vertical_origins.h"

namespace kobalt {
struct ReaderFootnoteProbe
{
    static ColumnView &view(EngineDocument &document) { return *document.engine_; }
};
} // namespace kobalt

using namespace kobalt;

static QRect ink(const QImage &image)
{
    QRect box;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const auto c = image.pixel(x, y);
            if (qRed(c) < 100 && qGreen(c) < 100 && qBlue(c) < 100)
                box = box.united(QRect(x, y, 1, 1));
        }
    return box;
}

static void checkVerticalOrigins()
{
    auto *parent = hb_font_create(hb_face_get_empty());
    auto *funcs = hb_font_funcs_create();
    int calls = 0;
    hb_font_funcs_set_glyph_v_origin_func(
            funcs,
            [](hb_font_t *font, void *data, hb_codepoint_t glyph, hb_position_t *x,
               hb_position_t *y, void *) -> hb_bool_t {
                ++*static_cast<int *>(data);
                hb_font_get_scale(font, x, y);
                *x += int(glyph);
                return true;
            },
            nullptr, nullptr);
    hb_font_set_funcs(parent, funcs, &calls, nullptr);
    hb_font_funcs_destroy(funcs);
    blaze::VerticalOrigins origins;
    const auto check = [&](unsigned glyph, int expectedCalls, int size) {
        hb_position_t x = 0, y = 0;
        require(hb_font_get_glyph_v_origin(origins.font(parent), glyph, &x, &y)
                        && x == size + int(glyph) && y == -size && calls == expectedCalls,
                "A vertical origin was reused for a different glyph or font size");
    };
    hb_font_set_scale(parent, 64, -64);
    check(7, 1, 64);
    check(7, 1, 64);
    check(7 + blaze::VerticalOrigins::capacity, 2, 64);
    check(7, 3, 64);
    hb_font_set_scale(parent, 96, -96);
    check(7, 4, 96);
    origins.clear();
    check(7, 5, 96);
    hb_font_destroy(parent);
}

static void checkNominalFallback()
{
    const auto original = fontMan->GetFallbackFontFaces();
    const lString8 serif("Noto Serif"), japanese("Noto Serif CJK JP");
    require(fontMan->SetFallbackFontFaces(serif + "|" + japanese),
            "Cannot select the vertical fallback fixture");
    auto check = [&](int px, int weight, bool italic, const lString8 &after,
                     const lString8 &family) {
        auto expected = fontMan->GetFallbackFont(px, weight, italic, after);
        require(!expected.isNull() && expected->getTypeFace() == family
                        && expected->getSize() == px,
                "Vertical fallback fixture selected the wrong face");
        for (int i = 0; i < 2; ++i)
            require(fontMan->GetNominalFallbackFont(px, weight, italic, after).get()
                            == expected.get(),
                    "Vertical fallback changed the selected font instance");
    };
    for (int px : { 31, 32 }) {
        for (bool italic : { false, true }) {
            for (int weight : { 400, 700 }) {
                check(px, weight, italic, lString8(), serif);
                check(px, weight, italic, serif, japanese);
                require(fontMan->GetNominalFallbackFont(px, weight, italic, japanese).isNull(),
                        "Vertical fallback continued beyond the final face");
            }
        }
    }
    // Ruby alternates the font size at the same place in the chain.
    for (int px : { 32, 16, 32, 16 })
        check(px, 400, false, serif, japanese);

    // Asking for hyphenation takes the full HarfBuzz path. Three characters
    // are too few to insert a hyphen, so all widths and flags must agree.
    auto font = fontMan->GetNominalFallbackFont(32, 400, false, lString8());
    for (bool vertical : { false, true }) {
        unsigned hints = LFNT_HINT_DIRECTION_KNOWN | LFNT_HINT_IS_FALLBACK_FONT
                | LFNT_HINT_BEGINS_PARAGRAPH | LFNT_HINT_ENDS_PARAGRAPH;
        if (vertical)
            hints |= LFNT_HINT_IS_VERTICAL | LFNT_HINT_DIRECTION_IS_TTB;
        for (const lString32 run : { U"字", U"日本語", U"がッー", U"「文」", U"字、。", U"字A文",
                                     U"か\u3099き", U"漢\U000E0100字", U"字 文" }) {
            const auto compare = [&](int limit, int expectedFit) {
                lUInt16 widths[3]{}, reference[3]{};
                lUInt8 flags[3]{}, referenceFlags[3]{};
                const int fit =
                        font->measureText(run.c_str(), run.length(), reference, referenceFlags,
                                          limit, U'?', nullptr, 0, true, hints);
                require(fit == expectedFit && reference[0] > 0,
                        "Unexpected Japanese fallback width");
                const int actual = font->measureText(run.c_str(), run.length(), widths, flags,
                                                     limit, U'?', nullptr, 0, false, hints);
                require(actual == fit && std::equal(widths, widths + fit, reference)
                                && std::equal(flags, flags + run.length(), referenceFlags),
                        "Fallback changed Japanese widths or cluster flags");
                return reference[0];
            };
            const auto first = compare(512, run.length());
            if (run == U"日本語")
                compare(first, 1);
        }
    }
    // The vertical origin cache belongs to one size and one hinting mode.
    // Compare with ordinary shaping after warming and replacing the font.
    for (int px : { 32, 16 }) {
        auto face = fontMan->GetNominalFallbackFont(px, 400, false, serif);
        const auto originalMode = face->getHintingMode();
        const unsigned hints =
                LFNT_HINT_DIRECTION_KNOWN | LFNT_HINT_IS_VERTICAL | LFNT_HINT_DIRECTION_IS_TTB;
        for (auto mode : { HINTING_MODE_DISABLED, HINTING_MODE_AUTOHINT, originalMode }) {
            face->setHintingMode(mode);
            for (const auto *run : { U"日本語", U"がッー", U"「文」", U"日本語" }) {
                lUInt16 widths[3]{}, reference[3]{};
                lUInt8 flags[3]{}, referenceFlags[3]{};
                const int fit = face->measureText(run, 3, reference, referenceFlags, 512, U'?',
                                                  nullptr, 0, true, hints);
                const int actual = face->measureText(run, 3, widths, flags, 512, U'?', nullptr, 0,
                                                     false, hints);
                require(fit == 3 && actual == fit && std::equal(widths, widths + 3, reference)
                                && std::equal(flags, flags + 3, referenceFlags),
                        "Cached vertical origins changed the glyph measurements");
            }
        }
        face->clearCache();
    }
    require(fontMan->SetFallbackFontFaces(japanese + "|" + serif), "Cannot reorder fallback fonts");
    check(32, 700, true, lString8(), japanese);
    check(32, 700, true, japanese, serif);
    require(fontMan->GetNominalFallbackFont(32, 700, true, serif).isNull(),
            "Vertical fallback retained a previous next face");
    fontMan->gc();
    check(32, 700, true, japanese, serif);
    require(fontMan->SetFallbackFontFaces(serif + "|" + serif), "Cannot shorten the chain");
    check(32, 700, true, japanese, serif);
    require(fontMan->GetNominalFallbackFont(32, 700, true, serif).isNull(),
            "A duplicate fallback created a loop");
    require(fontMan->SetFallbackFontFaces(original), "Cannot restore the fallback chain");
}

// Writes a face of the bundled CJK collection as a font of its own, without its
// vertical metrics and without its vertical glyph forms. Many Chinese fonts have neither.
static void writePlainChineseFont(const QString &path, int index, const QByteArray &original,
                                  const QByteArray &family)
{
    QFile source(test::readerAssets().file("fonts/NotoSerifCJK-Regular.ttc"));
    require(source.open(QIODevice::ReadOnly), "Cannot read the bundled CJK collection");
    const auto collection = source.readAll();
    const auto u16 = [&](qsizetype at) {
        return qFromBigEndian<quint16>(collection.constData() + at);
    };
    const auto u32 = [&](qsizetype at) {
        return qFromBigEndian<quint32>(collection.constData() + at);
    };
    const auto face = u32(12 + 4 * index);
    QByteArray records, tables;
    int kept = 0;
    const QByteArrayList dropped{ "vhea", "vmtx", "VORG", "GSUB" };
    const int count = u16(face + 4);
    for (int i = 0; i < count; ++i)
        kept += !dropped.contains(collection.mid(face + 12 + 16 * i, 4));
    const auto append32 = [](QByteArray &bytes, quint32 value) {
        value = qToBigEndian(value);
        bytes.append(reinterpret_cast<const char *>(&value), 4);
    };
    for (int i = 0; i < count; ++i) {
        const auto record = face + 12 + 16 * i;
        const auto tag = collection.mid(record, 4);
        if (dropped.contains(tag))
            continue;
        auto table = collection.mid(u32(record + 8), u32(record + 12));
        if (tag == "name") {
            const auto wide = [](const QByteArray &text) {
                QByteArray result;
                for (const char c : text)
                    result.append('\0').append(c);
                return result;
            };
            require(family.size() == original.size() && table.contains(wide(original)),
                    "Cannot rename the Chinese fixture font");
            table.replace(wide(original), wide(family));
        }
        records += tag + collection.mid(record + 4, 4);
        append32(records, 12 + 16 * kept + tables.size());
        append32(records, table.size());
        tables += table.append(QByteArray((4 - table.size() % 4) % 4, '\0'));
    }
    QByteArray header = collection.mid(face, 4);
    header.append('\0').append(char(kept)).append(QByteArray(6, '\0'));
    QFile font(path);
    require(font.open(QIODevice::WriteOnly)
                    && font.write(header + records + tables)
                            == header.size() + records.size() + tables.size(),
            "Cannot write the Chinese fixture font");
}

// The ink of each glyph down a single column.
static QVector<QRect> columnInk(const QImage &image)
{
    QVector<QRect> result;
    const auto all = ink(image);
    for (int y = all.top(); y <= all.bottom(); ++y) {
        const auto row = ink(image.copy(0, y, image.width(), 1)).translated(0, y);
        if (row.isEmpty())
            continue;
        if (!result.isEmpty() && result.last().bottom() == y - 1)
            result.last() = result.last().united(row);
        else
            result.append(row);
    }
    return result;
}

static void checkChinesePunctuation()
{
    const QByteArray plain("Plain Chinese TCX"), bundled("Noto Serif CJK TC");
    const QByteArray plainSimplified("Plain Chinese SCX"), simplified("Noto Serif CJK SC");
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create the Chinese font directory");
    writePlainChineseFont(directory.filePath("plain-tc.otf"), 3, bundled, plain);
    writePlainChineseFont(directory.filePath("plain-sc.otf"), 2, simplified, plainSimplified);
    const auto fonts = engineFontInputs(test::readerAssets(), {}, directory.path());
    const auto column = [&](const QByteArray &family, const QByteArray &language,
                            const QByteArray &text) {
        test::EpubPackage package("Chinese punctuation", language);
        package.version = "3.0";
        package.spine = { "v.xhtml" };
        const auto data =
                test::epub({ { "v.xhtml",
                               "<html xmlns='http://www.w3.org/1999/xhtml' lang='" + language
                                       + "'><head><style>body{margin:0;writing-mode:vertical-rl}"
                                         "p{margin:0;text-indent:0}</style></head><body><p>"
                                       + text + "</p></body></html>" } },
                           package);
        EngineDocument reader(fonts);
        QString error;
        require(reader.openResources(
                        test::memoryResources(data), test::resourceSizes(data), QSize(600, 1100),
                        QJsonObject{ { "font_face", QString::fromLatin1(family) } }, &error),
                qPrintable(error));
        require(reader.fontFaces().contains(QString::fromLatin1(family)),
                "The Chinese fixture font was not registered");
        return columnInk(reader.image(0));
    };
    // Every character leaves a gap above and below its ink, so each has one entry.
    const QByteArray text("口一𨳒，口。「口」、（口）口");

    enum { FirstBox, Comma = 3, SecondBox, Stop, Count = 14 };

    const auto reference = column(bundled, "zh-TW", text);
    require(reference.size() == Count, "Chinese punctuation touches a neighbouring character");
    const auto center = [](const QRect &box) { return QRectF(box).center(); };
    const auto em = (center(reference[SecondBox]) - center(reference[FirstBox])).y() / 4;
    for (const int mark : { Comma, Stop })
        require(qAbs(center(reference[mark]).x() - center(reference[FirstBox]).x()) < em * 0.15,
                "Traditional Chinese punctuation left the middle of the column");
    require(qAbs(center(reference[Stop]).y() - center(reference[SecondBox]).y() - em) < em * 0.15,
            "A centred full stop left the middle of its slot");
    const auto samePlaces = [&](const QVector<QRect> &boxes, const QVector<QRect> &expected,
                                double tolerance, const char *message) {
        require(boxes.size() == expected.size(), message);
        for (int i = 0; i < boxes.size(); ++i)
            require(qAbs(boxes[i].top() - expected[i].top()) <= tolerance
                            && qAbs(boxes[i].bottom() - expected[i].bottom()) <= tolerance
                            && qAbs(boxes[i].left() - expected[i].left()) <= tolerance
                            && qAbs(boxes[i].right() - expected[i].right()) <= tolerance,
                    qPrintable(QStringLiteral("%1: glyph %2").arg(QLatin1String(message)).arg(i)));
    };
    // Without vertical tables, the same outlines must end up in the same places.
    samePlaces(column(plain, "zh-TW", text), reference, 2,
               "A font without vertical metrics misplaced Traditional Chinese");
    // The Japanese face is the default fallback. It selects the centred marks by language.
    samePlaces(column("Noto Serif CJK JP", "zh-TW", text), reference, 2,
               "The Japanese face misplaced Traditional Chinese");
    // Simplified Chinese marks sit in a corner, which differs between the horizontal
    // and vertical forms. The plain font has only the horizontal ones.
    const QByteArray corners("口，口。」口、口");
    const auto cornerReference = column(simplified, "zh-CN", corners);
    require(cornerReference.size() == 8, "Simplified Chinese punctuation touches a neighbour");
    samePlaces(column(plainSimplified, "zh-CN", corners), cornerReference, em * 0.1,
               "A font without vertical forms misplaced Simplified Chinese");
    // Japanese keeps the full stop in the upper right corner, in half an em.
    const auto japanese = column("Noto Serif CJK JP", "ja", "口。「口」口");
    require(japanese.size() == 6 && center(japanese[1]).x() > center(japanese[0]).x() + em * 0.2
                    && center(japanese[3]).y() - center(japanese[0]).y() < em * 2.7,
            "Japanese punctuation lost its corner position or half-em slot");
    // Each language keeps its own rules inside a book in the other language.
    const QByteArray passage("口，口。「口」、口！口");
    const auto mixed = [&](const QByteArray &book, const QByteArray &language) {
        return column("Noto Serif CJK JP", book,
                      "<span lang='" + language + "'>" + passage + "</span>");
    };
    require(mixed("zh-TW", "ja") == column("Noto Serif CJK JP", "ja", passage),
            "Japanese text in a Chinese book lost its spacing");
    require(mixed("ja", "zh-TW") == column("Noto Serif CJK JP", "zh-TW", passage),
            "Chinese text in a Japanese book lost its spacing");
    // A mark in an element of its own has no script, but still follows the language.
    require(column(bundled, "ja", "口<span>。</span>口") == column(bundled, "ja", "口。口"),
            "Japanese punctuation in its own element changed its slot");
    // Chinese has no extra space after an exclamation mark. Japanese adds one em.
    const auto gap = [&](const QByteArray &family, const QByteArray &language) {
        const auto boxes = column(family, language, "口！口");
        return center(boxes.last()).y() - center(boxes.first()).y();
    };
    require(qAbs(gap(bundled, "zh-TW") - 2 * em) <= 2
                    && qAbs(gap("Noto Serif CJK JP", "ja") - 3 * em) <= 2,
            "Wrong spacing after a vertical exclamation mark");
    // Ideographs after Extension G stay upright. None of the fonts has this one, so
    // compare the boxes that replace it with those of an Extension B character.
    const auto missing = column(bundled, "zh-TW", "口𲎯口"),
               known = column(bundled, "zh-TW", "口𠮶口");
    require(missing == known, "An ideograph in Extension H was laid out as Latin text");
}

// Checks vertical Japanese and Chinese text: column layout, page progression, selection, reflow, mixed writing modes and combined underline and overline.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkVerticalOrigins();
    checkChinesePunctuation();
    // A rotated run may draw wider than it measured. Growth must preserve
    // every row and leave overflow spacing empty, including repeated growth.
    int width = 57;
    constexpr int height = 46;
    auto *buffer = new unsigned char[width * height]();
    buffer[(height - 1) * width + width - 1] = 127;
    ensureVerticalRotationBufferWidth(buffer, width, height, 58);
    require(width >= 58 && buffer[(height - 1) * width + 56] == 127
                    && buffer[(height - 1) * width + 57] == 0,
            "Rotated text growth lost a row or retained unrelated glyph pixels");
    const int previousWidth = width;
    buffer[width - 1] = 91;
    ensureVerticalRotationBufferWidth(buffer, width, height, previousWidth + 1);
    require(width > previousWidth && buffer[previousWidth - 1] == 91 && buffer[previousWidth] == 0,
            "Repeated rotated text growth lost pixels or left spacing uninitialized");
    delete[] buffer;

    const auto chapter = [](const QByteArray &mode) {
        return QByteArray(
                       "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>body{margin:0;writing-mode:")
                + mode
                + ";font-family: Noto Serif CJK JP}p{margin:0;text-indent:0}</style></head><body><p>日本語縦書文章</p></body></html>";
    };
    kobalt::test::EpubPackage dataPackage("Writing modes", "ja");
    dataPackage.version = "3.0";
    dataPackage.spine = { "v.xhtml", "h.xhtml" };
    dataPackage.spineAttributes = "page-progression-direction='rtl'";
    auto data = kobalt::test::epub(
            { { "v.xhtml", chapter("vertical-rl") }, { "h.xhtml", chapter("horizontal-tb") } },
            dataPackage);
    data["v.xhtml"].replace("日本語縦書文章", "日本語縦書文章春夏秋冬花鳥風");
    data["v.xhtml"].replace("p{margin:0;text-indent:0}",
                            "p{margin:0;margin-inline-end:2em;text-indent:0}");
    const auto open = [&](EngineDocument &reader, QString *error) {
        return reader.openResources(kobalt::test::memoryResources(data),
                                    kobalt::test::resourceSizes(data), QSize(600, 800), {}, error);
    };
    {
        QImage first;
        const auto longNote = QByteArray("春夏秋冬").repeated(200);
        for (const auto &note : { QByteArray("春夏秋冬"), QByteArray("花鳥風月"), longNote }) {
            auto content = chapter("vertical-rl");
            content.replace("<html ", "<html xmlns:epub='http://www.idpf.org/2007/ops' ");
            content.replace("</p></body>",
                            "<a id='ref' epub:type='noteref' href='#fn'>1</a></p>"
                            "<aside id='fn' epub:type='footnote'><p>"
                                    + note + "<a href='#ref'>返</a></p></aside></body>");
            auto book = data;
            book["v.xhtml"] = content;
            EngineDocument reader(test::readerFonts());
            QString error;
            require(reader.openResources(test::memoryResources(book), test::resourceSizes(book),
                                         QSize(600, 800), { { "inpage_footnotes", true } }, &error),
                    qPrintable(error));
            if (note == longNote) {
                auto *pages = ReaderFootnoteProbe::view(reader).getPageList();
                require(pages->length() > 1 && pages->hasMixedWritingModes(),
                        "Expected a mixed book with a continued note");
                const auto &page = *(*pages)[1];
                require(!page.height && page.footnotes.length()
                                && css_wm_is_vertical(page.writing_mode)
                                && !ink(reader.image(1)).isEmpty(),
                        "A vertical note lost its columns on a note-only page");
                continue;
            }
            const auto image = reader.image(0);
            const auto left = image.copy(0, 0, image.width() / 2, image.height());
            if (!first.isNull())
                require(left != first, "Vertical note text is missing from the left margin");
            first = left;
            bool found = false;
            for (const auto &link : reader.pageLinks()) {
                if (reader.linkDetails(link.source).label != QString::fromUtf8("返"))
                    continue;
                require(!link.rectangles.isEmpty(), "Missing vertical note backlink geometry");
                const auto point = link.rectangles.first().center();
                require(left.rect().contains(point)
                                && !ink(image.copy(link.rectangles.first())).isEmpty()
                                && reader.annotationTokenAt(point).text == QString::fromUtf8("返"),
                        "Vertical note backlink does not select the displayed character");
                found = true;
            }
            require(found, "Missing vertical note backlink");
        }
    }
    const auto checkLookup = [](EngineDocument &reader, const char *glyph) {
        const auto text = QString::fromUtf8(glyph);
        const auto hits = reader.searchPage(text, 0).hits;
        require(hits.size() == 1, qPrintable("Cannot locate vertical fixture glyph " + text));
        const auto rects = reader.rangeRects(hits.first().start, hits.first().end);
        require(rects.size() == 1, qPrintable("Missing vertical glyph geometry for " + text));
        const auto token = reader.annotationTokenAt(rects.first().center());
        require(token.text == text,
                qPrintable("Selecting vertical " + text + " returned '" + token.text + "'"));
        const auto range =
                reader.annotationRange(token.start, token.end, token.start, token.end, true, true);
        require(reader.textRange(range.start, range.end, true).text == text,
                qPrintable("Cannot extract lookup query for vertical " + text));
    };
    QString error;
    {
        const auto originalChapter = data["v.xhtml"];
        data["v.xhtml"].replace("Noto Serif CJK JP", "Instrument Serif");
        data["v.xhtml"].replace(
                "日本語縦書文章春夏秋冬花鳥風",
                "これは縦書きの日本語です。<ruby>漢字<rt>かんじ</rt></ruby>を読みます。");
        EngineDocument reader(test::readerFonts());
        require(open(reader, &error), qPrintable(error));
        ltext_reset_vert_fallback_size();
        for (int page = 0; page < reader.pages(); ++page)
            require(!reader.image(page).isNull(), "Cannot draw the vertical fallback fixture");
        int samples, mismatches, difference;
        ltext_get_vert_fallback_size(&samples, &mismatches, &difference);
        require(samples > 0 && mismatches == 0, "Japanese fallback used the wrong nominal size");
        checkNominalFallback();
        require(reader.go(0), "Cannot return to the vertical fallback chapter");
        checkLookup(reader, "漢");
        data["v.xhtml"] = originalChapter;
    }
    EngineDocument model(test::readerFonts());
    require(open(model, &error), qPrintable(error));
    require(model.pages() == 2, "Separate writing modes must occupy separate pages");
    const auto v = model.image(0), h = model.image(1);
    const auto vb = ink(v), hb = ink(h);
    std::printf("vertical %d,%d %dx%d; horizontal %d,%d %dx%d\n", vb.x(), vb.y(), vb.width(),
                vb.height(), hb.x(), hb.y(), hb.width(), hb.height());
    if (argc > 1) {
        v.save(QString::fromLocal8Bit(argv[1]) + "/vertical.png");
        h.save(QString::fromLocal8Bit(argv[1]) + "/horizontal.png");
    }
    require(vb.height() > vb.width() * 3, "Japanese text did not form a vertical column");
    require(hb.width() > hb.height() * 3, "Horizontal chapter inherited vertical layout");
    require(vb.center().x() > 300, "Vertical column must start on the right");
    require(model.state().value("page_progression_rtl").toBool(), "EPUB page progression was lost");
    require(model.go(0), "Cannot return to the vertical chapter");
    bool selected = false;
    for (int y = vb.top(); y <= vb.bottom() && !selected; y += 4)
        for (int x = vb.left(); x <= vb.right() && !selected; x += 4) {
            const auto word = model.wordAt({ x, y });
            if (word.text.isEmpty())
                continue;
            require(!model.rangeRects(word.start, word.end).isEmpty(),
                    "Vertical selection lost its highlight");
            const auto geometry = model.annotationGeometry(word.start, word.end);
            require(geometry.vertical && geometry.start.visible && geometry.end.visible,
                    "Vertical source endpoints or explicit writing axis are missing");
            require(geometry.start.outward == QPoint(0, -1) && geometry.end.outward == QPoint(0, 1),
                    "Vertical endpoint normals did not rotate with the source glyph");
            require(geometry.start.first.y() == geometry.start.last.y()
                            && geometry.end.first.y() == geometry.end.last.y()
                            && geometry.start.first.y() < geometry.end.first.y(),
                    "Vertical endpoint spans did not rotate across the column");
            require(model.goTo(word.start), "Vertical selection position cannot be restored");
            selected = true;
        }
    require(selected, "Vertical glyphs cannot be selected");
    for (const auto *glyph :
         { "日", "本", "語", "縦", "書", "文", "章", "春", "夏", "秋", "冬", "花", "鳥", "風" })
        checkLookup(model, glyph);
    require(model.annotationTokenAt({ vb.center().x(), vb.bottom() + 48 }).text.isEmpty(),
            "Blank space below the vertical text selected a glyph");
    const auto anchor = model.position();
    require(model.style(56, model.spacing()), "Cannot reflow vertical text");
    require(model.goTo(anchor), "Vertical bookmark did not survive reflow");
    require(model.pagesOf({ anchor }).first() == model.page(),
            "Vertical bookmark resolved to the wrong page");
    // A single spine item must restore the parent direction after a mixed block.
    data["book.opf"].replace("<itemref idref='" + kobalt::test::epubItemId("h.xhtml") + "'/>", "");
    for (const bool vertical : { true, false }) {
        const QByteArray outer = vertical ? "vertical-rl" : "horizontal-tb";
        const QByteArray inner = vertical ? "horizontal-tb" : "vertical-rl";
        auto content = chapter(outer);
        content.replace("</body>",
                        "<div style='writing-mode:" + inner
                                + "'><p>日本語横書文章</p></div><p>日本語続文章</p></body>");
        data["v.xhtml"] = content;
        EngineDocument mixed(test::readerFonts());
        require(open(mixed, &error), qPrintable(error));
        require(mixed.pages() == 3, "Mixed blocks must occupy three separate pages");
        for (int page = 0; page < 3; ++page) {
            const auto bounds = ink(mixed.image(page));
            const bool expectedVertical = page == 1 ? !vertical : vertical;
            require(expectedVertical ? bounds.height() > bounds.width() * 3
                                     : bounds.width() > bounds.height() * 3,
                    "A mixed block or following paragraph used the wrong writing direction");
        }
    }
    // Inline mixtures open without a book-wide rejection; their layout can still be incorrect.
    for (const auto *display : { "inline", "inline-block" }) {
        auto content = chapter("vertical-rl");
        content.replace("日本語縦書文章",
                        QByteArray("日本語<span style='writing-mode:horizontal-tb;display:")
                                + display + "'>Horizontal</span>続文章");
        data["v.xhtml"] = content;
        EngineDocument mixed(test::readerFonts());
        require(open(mixed, &error), qPrintable(error));
        require(!ink(mixed.image(0)).isEmpty(), "Inline mixed content rendered an empty page");
    }
    // Use an inherited writing mode on the decorated paragraph. Its background
    // image belongs inside its painted column, including when the column is on the right.
    QImage tile(8, 8, QImage::Format_RGB32);
    tile.fill(Qt::black);
    for (int y = 0; y < tile.height(); ++y)
        tile.setPixelColor(0, y, Qt::white);
    QBuffer png;
    require(png.open(QIODevice::WriteOnly) && tile.save(&png, "PNG"), "Encode background tile");
    data["tile.png"] = png.data();
    data["book.opf"].replace("</manifest>",
                             "<item id='tile' href='tile.png' media-type='image/png'/></manifest>");
    for (const auto *mode : { "vertical-rl", "vertical-lr" }) {
        QImage pages[4];
        for (int variant = 0; variant < 4; ++variant) {
            auto content = chapter(mode);
            QByteArray rule = "p{border:3px solid black;background-color:";
            rule += variant ? "#bbb;" : "white;";
            if (variant == 2)
                rule += "background-image:url(tile.png);background-repeat:no-repeat;"
                        "background-position:50% 50%;";
            if (variant == 3)
                rule += "background-image:url(tile.png);background-repeat:repeat-y;"
                        "background-size:8px 5%;background-position:50% 25%;";
            content.replace("</style>", rule + "}</style>");
            data["v.xhtml"] = content;
            EngineDocument decorated(test::readerFonts());
            require(open(decorated, &error), qPrintable(error));
            pages[variant] = decorated.image(0);
            require(!pages[variant].isNull(), "Cannot draw a decorated vertical box");
            if (argc > 1)
                require(pages[variant].save(QStringLiteral("%1/%2-box-%3.png")
                                                    .arg(QString::fromLocal8Bit(argv[1]),
                                                         QString::fromLatin1(mode))
                                                    .arg(variant)),
                        "Save vertical box capture");
        }
        const auto border = ink(pages[0]);
        QRect fill, image, repeated;
        for (int y = 0; y < pages[0].height(); ++y) {
            for (int x = 0; x < pages[0].width(); ++x) {
                if (pages[0].pixel(x, y) != pages[1].pixel(x, y))
                    fill = fill.united(QRect(x, y, 1, 1));
                if (pages[1].pixel(x, y) != pages[2].pixel(x, y))
                    image = image.united(QRect(x, y, 1, 1));
                if (pages[1].pixel(x, y) != pages[3].pixel(x, y))
                    repeated = repeated.united(QRect(x, y, 1, 1));
            }
        }
        require(fill.height() > 3 * fill.width() && border.contains(fill) && border != fill,
                "The vertical background fill left its border");
        require(image.width() > 1 && image.height() > 1 && fill.contains(image),
                "The vertical background image left its filled column");
        require(repeated.height() > 2 * image.height() && repeated.width() <= fill.width(),
                "The vertical background tile did not repeat down the column");
    }
    // Combined decorations must equal the union of each separate stroke,
    // including an overline that continues through a nested underline span.
    for (const auto *mode : { "vertical-rl", "vertical-lr" }) {
        for (const bool nested : { false, true }) {
            QImage pages[3];
            for (int variant = 0; variant < 3; ++variant) {
                const bool underline = variant != 0, overline = variant != 1;
                const QByteArray rules = underline && overline ? "underline overline"
                        : underline                            ? "underline"
                                                               : "overline";
                const QByteArray text = nested
                        ? "<span style='text-decoration:"
                                + QByteArray(overline ? "overline" : "none")
                                + "'>日本<span style='font-size:150%;text-decoration:"
                                + QByteArray(underline ? "underline" : "none")
                                + "'>語縦</span>書文章</span>"
                        : "<span style='text-decoration:" + rules + "'>日本語縦書文章</span>";
                auto content = chapter(mode);
                content.replace("日本語縦書文章", text);
                data["v.xhtml"] = content;
                EngineDocument decorated(test::readerFonts());
                require(open(decorated, &error), qPrintable(error));
                pages[variant] = decorated.image(0);
            }
            for (int y = 0; y < pages[2].height(); ++y)
                for (int x = 0; x < pages[2].width(); ++x)
                    require(qGray(pages[2].pixel(x, y))
                                    == qMin(qGray(pages[0].pixel(x, y)),
                                            qGray(pages[1].pixel(x, y))),
                            "Combined vertical decorations lost a stroke or changed its edge");
        }
    }
    std::puts(
            "PASS: mixed chapters and blocks, inline acceptance, page progression, selection and reflow");
}
