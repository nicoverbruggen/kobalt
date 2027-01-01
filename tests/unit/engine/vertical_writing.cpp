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
#include <QSet>
#include <QTemporaryDir>
#include <QTransform>
#include <QtEndian>
#include <algorithm>
#include <cstdio>
#include "engine/blaze/extensions/vertical/lvfntman_vert.h"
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
    // Drawing the first page needs the fonts of the layout before it. The list of
    // instances drops a font that nothing else holds, so the next one is another object.
    fontMan->gc();
    {
        const auto font = fontMan->GetNominalFallbackFont(29, 700, false, japanese);
        const int references = font.getRefCount();
        fontMan->gc();
        require(references == 3 && font.getRefCount() == 3,
                "Layout dropped the vertical fallback fonts");
    }
    check(32, 700, true, japanese, serif);
    require(fontMan->SetFallbackFontFaces(serif + "|" + serif), "Cannot shorten the chain");
    check(32, 700, true, japanese, serif);
    require(fontMan->GetNominalFallbackFont(32, 700, true, serif).isNull(),
            "A duplicate fallback created a loop");
    require(fontMan->SetFallbackFontFaces(original), "Cannot restore the fallback chain");
}

// Writes a face of the bundled CJK collection as a font of its own, without its
// vertical metrics and without its vertical glyph forms. Many Chinese fonts have neither.
// With `wrongOrigins`, the vertical metrics stay, but each glyph starts one em too high.
static void writePlainChineseFont(const QString &path, int index, const QByteArray &original,
                                  const QByteArray &family, bool wrongOrigins = false)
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
    const auto dropped = wrongOrigins ? QByteArrayList{ "VORG", "GSUB" }
                                      : QByteArrayList{ "vhea", "vmtx", "VORG", "GSUB" };
    qsizetype longMetrics = 0;
    const int count = u16(face + 4);
    for (int i = 0; i < count; ++i) {
        const auto record = face + 12 + 16 * i;
        kept += !dropped.contains(collection.mid(record, 4));
        if (collection.mid(record, 4) == "vhea")
            longMetrics = u16(u32(record + 8) + 34);
    }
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
        if (tag == "vmtx") {
            for (qsizetype at = 2; at + 2 <= table.size(); at += at < 4 * longMetrics - 2 ? 4 : 2) {
                const auto bearing = qFromBigEndian<qint16>(table.constData() + at);
                qToBigEndian<qint16>(bearing - 1000, table.data() + at);
            }
        }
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
    const QByteArray shifted("Wrong Origins TCX");
    writePlainChineseFont(directory.filePath("wrong-tc.otf"), 3, bundled, shifted, true);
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
    samePlaces(column(shifted, "zh-TW", text), reference, 2,
               "Wrong vertical origins moved characters out of their slots");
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
    // A decomposed kana combining mark must not add a second em in a font without vmtx.
    const auto plainDecomposed = column(plainSimplified, "ja", "口さ&#x309A;口");
    const auto plainPrecomposed = column(plainSimplified, "ja", "口ざ口");
    require(plainDecomposed.size() == plainPrecomposed.size()
                    && qAbs(plainDecomposed.last().top() - plainPrecomposed.last().top()) <= 2,
            "A combining mark added an extra vertical slot without vmtx");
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

// Checks the slots and spacing of symbols, combined characters, Latin text, tate-chu-yoko,
// ruby, quotation marks and emphasis marks.
static void checkVerticalSpacing()
{
    const auto fonts = test::readerFonts();
    const auto open = [&](EngineDocument &reader, const QByteArray &language,
                          const QByteArray &html, QString family) {
        test::EpubPackage package("Vertical spacing", language);
        package.version = "3.0";
        package.spine = { "v.xhtml" };
        const auto data =
                test::epub({ { "v.xhtml",
                               "<html xmlns='http://www.w3.org/1999/xhtml' lang='" + language
                                       + "'><head><style>body{margin:0;writing-mode:vertical-rl}"
                                         "p{margin:0;text-indent:0;line-height:2}"
                                         ".t{text-combine-upright:all}</style></head><body><p>"
                                       + html + "</p></body></html>" } },
                           package);
        QString error;
        if (family.isEmpty())
            family = language == "zh-CN"  ? "Noto Serif CJK SC"
                    : language == "zh-TW" ? "Noto Serif CJK TC"
                                          : "Noto Serif CJK JP";
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(600, 1100), QJsonObject{ { "font_face", family } },
                                     &error),
                qPrintable(error));
    };
    const auto page = [&](const QByteArray &language, const QByteArray &html, QString family = {}) {
        EngineDocument reader(fonts);
        open(reader, language, html, family);
        return reader.image(0);
    };
    // The distance between the middle of the first and the last character.
    const auto length = [&](const QByteArray &language, const QByteArray &html) {
        const auto boxes = columnInk(page(language, html));
        return QRectF(boxes.last()).center().y() - QRectF(boxes.first()).center().y();
    };
    const double em = length("ja", "口口口口口") / 4;
    const double latin = length("ja", "口A口");

    // The space around Latin text and after 、 counts for the place of a short line.
    // Figures, because the reader sets the alignment of paragraphs.
    const auto place = [&](const char *align, const char *text) {
        const auto ink = columnInk(page("ja",
                                        QByteArray("<figure style='margin:0;text-align:") + align
                                                + "'>" + text + "</figure>"));
        return QPointF(ink.first().top(), ink.last().bottom());
    };
    const auto start = place("left", "口口"), end = place("right", "口口");
    require(end.x() > start.x() + 100, "The alignment test has no line at the end of the column");
    for (const char *text : { "口A口A口A口", "口、「口」、「口」口" }) {
        const auto left = place("left", text), center = place("center", text),
                   right = place("right", text);
        require(qAbs(left.x() - start.x()) <= 2 && qAbs(right.y() - end.y()) <= 2
                        && qAbs(center.x() - left.x() - (right.y() - center.y())) <= 3,
                qPrintable(
                        QStringLiteral(
                                "Wrong place for %1: left %2, center %3 to %4, right %5 instead of %6")
                                .arg(QString::fromUtf8(text))
                                .arg(left.x())
                                .arg(center.x())
                                .arg(center.y())
                                .arg(right.y())
                                .arg(end.y())));
    }

    const struct
    {
        const char *language, *html;
        double expected;
        const char *message;
    } cases[] = {
        { "ja", "口か&#x309A;口", 2 * em, "A combining mark took a slot of its own" },
        { "ja", "口葛&#xE0100;口", 2 * em, "A variation selector took a slot of its own" },
        { "ja", "口★℃口", 3 * em, "Upright symbols got the spacing of Latin text" },
        { "ja", "口‼口", 3 * em, "Wrong spacing after a double exclamation mark" },
        { "ja", "口ｱｲ口", 2.5 * em, "Halfwidth katakana do not fit their slots" },
        { "ja", "口<span class='t'>23</span>口", 2 * em, "Tate-chu-yoko is not set solid" },
        { "ja", "口、<span class='t'>23</span>口", 3 * em,
          "No space between 、 and tate-chu-yoko" },
        { "ja", "口、<ruby>口<rt>一</rt></ruby>口", 3 * em, "No space between 、 and ruby" },
        { "ja", "口（A）口", latin + 1.5 * em, "Wrong spacing for Latin text in brackets" },
        { "ja", "口、A口", latin + 0.75 * em, "Wrong spacing for Latin text after 、" },
        { "ja", "口<ruby>口口<rt>Beijing</rt></ruby>口", 3 * em,
          "A Latin reading beside the text got upright slots" },
        { "ja", "口→口", 2 * em, "An arrow got the spacing of Latin text" },
        { "zh-TW", "口&#xF7A1;口", 2 * em, "A private character did not get its own slot" },
        { "ja", "口<span style='text-orientation:upright'>AB</span>口", 3 * em,
          "Upright Latin letters did not get their own slots" },
        { "ja", "口<span style='-epub-text-orientation:upright'>AB</span>口", 3 * em,
          "Upright Latin letters did not get their own slots" },
        { "ja", "口<span style='text-orientation:upright'>A B</span>口", 4 * em,
          "A space between upright letters did not get a full slot" },
        { "ja", "口<span style='text-orientation:upright'>ABCDEFGHIJKLMNOP</span>口", 17 * em,
          "A long upright Latin run lost upright slots" },
        { "ja", "口<span style='text-orientation:sideways'>三三</span>口", 3 * em,
          "Sideways ideographs are not set solid" },
        { "zh-TW", "口“口”口", 4 * em, "Chinese quotation marks lost their half-em slots" },
        { "zh-CN", "口“口”口", 4 * em, "Chinese quotation marks lost their half-em slots" },
    };

    for (const auto &test : cases) {
        const double actual = length(test.language, test.html);
        require(qAbs(actual - test.expected) <= 3,
                qPrintable(QStringLiteral("%1: %2 instead of %3")
                                   .arg(QString::fromUtf8(test.message))
                                   .arg(actual)
                                   .arg(test.expected)));
    }
    const auto infinity = columnInk(page("ja", "口∞口"));
    require(infinity.size() == 3 && infinity[1].width() > infinity[1].height(),
            "A symbol lies on its side");

    for (const QByteArray declaration :
         { "-epub-text-combine-horizontal:all", "-webkit-text-combine-upright:all",
           "-webkit-text-combine:horizontal" })
        require(qAbs(length("ja", "口<span style='" + declaration + "'>23</span>口") - 2 * em) <= 3,
                qPrintable("No tate-chu-yoko for " + declaration));

    // Marks stand to the right of the text. Punctuation gets none.
    const int right = ink(page("ja", "口口、口")).right() + 1;
    const auto emphasized = [&](const QByteArray &css) {
        return page("ja", "<span style='" + css + "'>口口</span>");
    };
    require(emphasized("text-emphasis:bogus") == emphasized("text-emphasis:none"),
            "Invalid emphasis produced sesame marks");
    require(emphasized("text-emphasis-color:red;text-emphasis:dot")
                            == emphasized("text-emphasis:dot")
                    && emphasized("text-emphasis:circle;text-emphasis:red")
                            == emphasized("text-emphasis:none"),
            "Shorthand kept a previous emphasis color or style");
    const auto redDots = emphasized("text-emphasis-style:dot;text-emphasis-color:red");
    require(redDots != emphasized("text-emphasis:none"), "Missing longhand dots");
    require(emphasized("text-emphasis:red dot") == redDots, "Color-first shorthand lost dots");
    require(emphasized("text-emphasis:dot filled red") == redDots,
            "Shape-first shorthand lost dots");
    require(emphasized(
                    "text-emphasis:dot filled red!important;text-emphasis-style:circle;text-emphasis-color:blue")
                    == redDots,
            "Emphasis shorthand lost priority");
    for (const QByteArray property :
         { "text-emphasis", "text-emphasis-style", "-webkit-text-emphasis-style",
           "-epub-text-emphasis-style" }) {
        const auto image =
                page("ja", "<span style='" + property + ":filled circle'>口口、口</span>");
        const auto marks = columnInk(image.copy(right, 0, image.width() - right, image.height()));
        require(marks.size() == 3, qPrintable("Wrong emphasis marks for " + property));
        for (const auto &mark : marks)
            require(mark.width() < em / 2 + 2, "An emphasis mark is larger than half the text");
    }

    // An apostrophe is part of its word, also in a font with fullwidth quotation marks.
    require(columnInk(page("zh-CN", "口<span style='text-decoration:overline'>n’t</span>口")).size()
                    == 3,
            "An apostrophe split its word");

    // The words of a Latin paragraph stay apart with fullwidth quotation marks.
    require(length("zh-CN", "I’I’ I") > length("zh-CN", "II I") + 1.8 * em,
            "Fullwidth quotation marks got too little space in Latin text");

    // A list marker stands just above its item, not at the end of the page.
    const auto list = columnInk(page("ja", "</p><ol><li>口口</li></ol><p>"));
    require(list.size() >= 3
                    && list[list.size() - 2].top() - list[list.size() - 3].bottom() < 1.5 * em,
            "A vertical list marker left its item");
    const auto item = QRectF(list.last()).center().x(), number = QRectF(list.first()).center().x();
    require(qAbs(item - number) < em / 2, "A vertical list marker left the column of its item");

    // Characters that come from a fallback font stay in their column.
    const auto fallback = page("ja", "口a≒ｱ口", "Libron");
    require(ink(fallback).width() < 1.3 * em, "A rotated fallback character left its column");

    const auto variant = columnInk(page("ja", "口葛&#xE0100;口", "Libron"));
    require(QRectF(variant.last()).center().y() - QRectF(variant.first()).center().y() < 2.1 * em,
            "A variation selector took a slot in a fallback font");
    const auto digits = columnInk(page("ja", "口<span class='t'>23</span>口", "Libron"));
    require(digits.size() == 3
                    && qAbs(digits[0].bottom() + digits[2].top() - digits[1].top()
                            - digits[1].bottom())
                            <= em * 0.15,
            "Tate-chu-yoko is not in the middle of its slot");
    require(qAbs(QRectF(digits[2]).center().y() - QRectF(digits[0]).center().y() - 2 * em) <= 2,
            "Wide tate-chu-yoko pushed the next character away");

    // Tate-chu-yoko that is too wide gets smaller. The next character stays in place.
    for (const QString &family : { QString(), QStringLiteral("Libron") }) {
        for (const QByteArray number : { "113", "2024" }) {
            const auto wide =
                    columnInk(page("ja", "口<span class='t'>" + number + "</span>口", family));
            require(wide.size() == 3 && wide[1].width() <= em * 1.05
                            && qAbs(wide[1].center().x() - wide[0].center().x()) <= em * 0.1
                            && qAbs(wide[2].center().y() - wide[0].center().y() - 2 * em) <= 3,
                    qPrintable("Wide tate-chu-yoko left its column: "
                               + QString::fromLatin1(number)));
        }
    }
    // Three strokes above each other become three strokes beside each other.
    const auto turned =
            columnInk(page("ja", "口<span style='text-orientation:sideways'>三</span>口"));
    require(turned.size() == 3, "A sideways ideograph was not turned");

    require(isVerticalClusterExtender(0x2640) && isVerticalClusterExtender(0x2695)
                    && isVerticalClusterExtender(0x2764),
            "A BMP symbol cannot finish a joined emoji");
    require(isUniformVerticalIdeograph(0x31a0) && !isUniformVerticalIdeograph(0xe0100),
            "Bopomofo and variation selectors have the wrong slot classification");
    // A joiner makes one emoji of two, where the font has it. The font has no picture of
    // a person joined to books, so the joiner is not drawn there.
    require(columnInk(page("ja", "口&#x1F468;&#x200D;&#x1F469;&#x200D;&#x1F467;口")).size()
                            < columnInk(page("ja", "口&#x1F468;&#x1F469;&#x1F467;口")).size()
                    && length("ja", "口&#x1F468;&#x200D;&#x1F469;&#x200D;&#x1F467;口")
                            == length("ja", "口&#x1F600;口"),
            "Joined emoji did not become one emoji");
    require(columnInk(page("ja", "口&#x1F600;&#x200D;&#x1F4DA;口"))
                    == columnInk(page("ja", "口&#x1F600;&#x1F4DA;口")),
            "An emoji joiner took space or drew a glyph");

    // A variation selector takes no space in horizontal text either.
    const auto horizontal = [&](const QByteArray &html) {
        return ink(page("ja", "</p><p style='writing-mode:horizontal-tb'>" + html + "</p><p>"))
                .width();
    };
    require(qAbs(horizontal("漢&#xE0100;字口") - horizontal("漢字口")) <= 1,
            "A variation selector left a gap in horizontal text");

    // A mark in another element than its character stays with that character. The
    // same goes for a mark that the font can't combine with its kana (さ゚).
    const auto sameInk = [&](const QByteArray &html, const QByteArray &expected) {
        for (const QByteArray direction : { "vertical-rl", "horizontal-tb" }) {
            const auto boxes = [&](const QByteArray &text) {
                return columnInk(page(
                        "ja", "</p><p style='writing-mode:" + direction + "'>" + text + "</p><p>"));
            };
            const auto actual = boxes(html), wanted = boxes(expected);
            bool same = actual.size() == wanted.size();
            for (int i = 0; same && i < actual.size(); ++i)
                same = (actual[i].topLeft() - wanted[i].topLeft()).manhattanLength() <= em * 0.12
                        && (actual[i].bottomRight() - wanted[i].bottomRight()).manhattanLength()
                                <= em * 0.12;
            require(same, qPrintable("A mark left its character in " + direction + ": " + html));
        }
    };
    sameInk("口か<span>&#x309A;</span>口", "口か&#x309A;口");
    sameInk("口さ&#x309A;口", "口ざ口");
    sameInk("口葛<span>&#xE0100;</span>口", "口葛口");
    sameInk("口e<span>&#x301;</span>a口", "口e&#x301;a口");

    // Bopomofo tones stand to the right of their symbol and take no space. Beside
    // Latin letters they are letters.
    const auto plain = page("zh-TW", "口ㄍㄨㄛ口"), toned = page("zh-TW", "口ㄍㄨㄛˊ口");
    const auto symbols = columnInk(plain);
    const int edge = ink(plain).right() + 1;
    const auto tone = ink(toned.copy(edge, 0, toned.width() - edge, toned.height()));
    require(columnInk(toned).last().top() == symbols.last().top(), "A Bopomofo tone took space");
    require(tone.width() > em * 0.2 && tone.center().y() > symbols[2].bottom()
                    && tone.center().y() < symbols.last().top(),
            "A Bopomofo tone is not beside its symbol");
    require(columnInk(page("zh-TW", "口aˇa口")).last().top()
                    > columnInk(page("zh-TW", "口aa口")).last().top() + em / 4,
            "ˇ took no space in Latin text");

    const auto uprightTone = page("zh-TW", "口<span style='text-orientation:upright'>ˇ</span>口");
    require(columnInk(uprightTone).last().top()
                    > columnInk(page("zh-TW", "口口")).last().top() + em / 4,
            "An upright spacing tone lost its advance");
    // Sideways emphasis marks must still advance past spacing tones.
    const auto sidewaysMarked = [&](const QByteArray &text) {
        return page("ja",
                    "<span style='text-orientation:sideways;text-emphasis:dot'>" + text
                            + "</span>");
    };
    const auto sidewaysPlain = page("ja", "<span style='text-orientation:sideways'>aˇb</span>");
    const int markEdge = ink(sidewaysPlain).right() + 1;
    const auto markStrip = [&](const QImage &img) {
        return img.copy(markEdge, 0, img.width() - markEdge, img.height());
    };
    const auto abMarks = markStrip(sidewaysMarked("ab"));
    const auto toneMarks = markStrip(sidewaysMarked("aˇb"));
    require(columnInk(toneMarks).size() == 3 && ink(toneMarks).bottom() > ink(abMarks).bottom() + 2,
            "Sideways emphasis marks stopped advancing at a spacing tone");

    // Hangul stored as separate letters looks the same as whole syllables, also
    // after a change of element.
    for (const QByteArray direction : { "vertical-rl", "horizontal-tb" }) {
        const auto start = "</p><p style='writing-mode:" + direction + "'>か<span>き</span>口";
        require(page("ja", start + "&#x1112;&#x1161;&#x11AB;&#x1100;&#x116E;&#x11A8;口")
                        == page("ja", start + "한국口"),
                qPrintable("Hangul letters did not make syllables in " + direction));
    }

    // ＞ points down in vertical text, so it is wide at the top.
    const auto greaterPage = page("ja", "口＞口");
    const auto greater = columnInk(greaterPage);
    require(greater.size() == 3, "Missing fullwidth greater-than sign");
    const auto top =
            ink(greaterPage.copy(greater[1].adjusted(0, 0, 0, -greater[1].height() * 3 / 4)));
    const auto tip =
            ink(greaterPage.copy(greater[1].adjusted(0, greater[1].height() * 3 / 4, 0, 0)));
    require(top.width() > tip.width() * 3 / 2
                    && qAbs(greater[1].center().x() - greater[0].center().x()) <= em * 0.1,
            "A fullwidth greater-than sign was not turned in its column");

    // Superscript moves to the right and subscript to the left, without a gap.
    const auto scripts = columnInk(page("ja", "口<sup>口</sup>口<sub>口</sub>口"));
    require(scripts.size() == 5 && scripts[1].center().x() > scripts[0].center().x() + em * 0.15
                    && scripts[3].center().x() < scripts[0].center().x() - em * 0.05,
            "Vertical superscript or subscript did not move sideways");
    require(length("ja", "口<sup>12</sup>口") < length("ja", "口12口") - em * 0.4,
            "Superscript got the spacing of Latin text");

    // Selection rectangles follow the characters.
    for (const QString &family : { QString(), QStringLiteral("Libron") }) {
        EngineDocument reader(fonts);
        open(reader, "ja",
             "口、日★目（国）<span class='t'>23</span>田A回<sup>12</sup>四<ruby>図<rt>ず</rt></ruby>。曰",
             family);
        const auto boxes = columnInk(reader.image(0).copy(0, 0, 600, 1100));
        for (const auto &[glyph, index] :
             { std::pair("日", 2), std::pair("目", 4), std::pair("国", 6), std::pair("田", 9),
               std::pair("回", 11) }) {
            const auto hits = reader.searchPage(QString::fromUtf8(glyph), 0).hits;
            require(hits.size() == 1 && boxes.size() > index, "Cannot find a selected character");
            const auto rects = reader.rangeRects(hits.first().start, hits.first().end);
            require(rects.size() == 1
                            && qAbs(QRectF(rects.first()).center().y()
                                    - QRectF(boxes[index]).center().y())
                                    <= em * 0.15,
                    qPrintable("The selection is beside " + QString::fromUtf8(glyph)));
        }
    }

    // Ruby takes the place of the emphasis marks.
    const QByteArray ruby("<ruby>口<rt>一</rt></ruby>");
    require(page("ja", ruby)
                    == page("ja", "<span style='text-emphasis:sesame'>" + ruby + "</span>"),
            "Emphasis marks cover the ruby");

    // A colon stays with the text before it when the small kana after it must
    // move away from the start of a column.
    const int capacity = columnInk(page("ja", QByteArray("口").repeated(80))).size();
    for (int count = capacity - 2; count <= capacity; ++count) {
        const auto image = page("ja", QByteArray("口").repeated(count) + "：ャ口");
        // The second column ends where the first one, with line-height 2, begins.
        const auto next =
                columnInk(image.copy(0, 0, ink(image).right() - int(em * 1.5), image.height()));
        require(!next.isEmpty() && next.first().height() > em * 0.5,
                "A column starts with a colon");
        const auto dot = page("zh-CN", QByteArray("口").repeated(count) + "·口口");
        const auto second =
                columnInk(dot.copy(0, 0, ink(dot).right() - int(em * 1.5), dot.height()));
        require(second.isEmpty() || second.first().height() > em * 0.5,
                "A column starts with a middle dot");
        // The tone ˙ stays in the column of its symbol.
        const auto before = page("zh-TW", QByteArray("口").repeated(count) + "˙ㄛ口口");
        const int column = ink(before).right() - int(em * 1.5);
        require(columnInk(before.copy(column, 0, before.width() - column, before.height()))
                                .last()
                                .height()
                        > em * 0.5,
                "A column ends with the tone of the next symbol");
    }
    // In horizontal text ˊ takes space, and must not start a line.
    for (int margin = 0; margin < 10; ++margin) {
        const auto image = page("zh-TW",
                                "</p><p style='writing-mode:horizontal-tb;margin-right:0."
                                        + QByteArray::number(margin) + "em'>"
                                        + QByteArray("ㄛˊ").repeated(20) + "</p><p>");
        const auto lines = columnInk(image);
        require(lines.size() >= 2, "Bopomofo did not fill a line");
        const auto second = image.copy(0, lines.first().bottom() + 1, image.width(), int(em * 1.9));
        const auto start = columnInk(second.transformed(QTransform().rotate(90))).first();
        require(start.width() > em * 0.5, "A line starts with a Bopomofo tone");
    }
}

// Line spacing moves vertical columns apart. It must leave the boxes around
// individual characters and nested commentary markers at their own font size.
static void checkVerticalInlineBoxes()
{
    constexpr int em = 40;
    const auto fonts = test::readerFonts();
    const auto render = [&](const QByteArray &mode, int spacing, const QByteArray &text) {
        test::EpubPackage package("Inline boxes", "zh-CN");
        package.version = "3.0";
        const auto data = test::epub(
                { { "v.xhtml",
                    "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>body{writing-mode:"
                            + mode
                            + "}p{margin:0;text-indent:0}.box{color:white;background:black;"
                              "border:1px solid black;width:0.9em;margin:2px 0}"
                              ".inverse{color:black;background:white}"
                              "</style></head><body><p>"
                            + text + "</p></body></html>" } },
                package);
        EngineDocument reader(fonts);
        QString error;
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(480, 720),
                                     { { "font_face", "Noto Serif CJK SC" },
                                       { "font_pixels", em },
                                       { "line_spacing", spacing },
                                       { "line_spacing_version", 1 } },
                                     &error),
                qPrintable(error));
        return reader.image(0);
    };
    for (const QByteArray mode : { "vertical-rl", "vertical-lr" }) {
        const QByteArray markers = "口<span class='box'>庚</span>口<span class='box'>蒙"
                                   "<span class='inverse'><span>側</span></span></span>側";
        const auto normal = render(mode, 140, markers);
        const auto weighted = [&](int weight) {
            return render(mode, 140,
                          "<span style='font-weight:" + QByteArray::number(weight) + "'>" + markers
                                  + "</span>");
        };
        require(weighted(600) == normal, "Bundled CJK markers gained synthetic semibold strokes");
        require(weighted(700) != normal, "Bundled CJK markers lost bold strokes");
        const auto wide = render(mode, 190, markers);
        const auto boxes = columnInk(normal);
        const auto spaced = columnInk(wide);
        require(boxes.size() == 5 && spaced.size() == 5, "Missing vertical inline marker");
        for (int i : { 1, 3 }) {
            const auto box = boxes[i];
            require(box.width() == spaced[i].width() && box.width() > em && box.width() < em * 1.4,
                    "Vertical inline marker grew with line spacing");
            require(normal.copy(box) == wide.copy(spaced[i]),
                    "Line spacing moved the glyph inside its border");
            require(qAbs(box.center().x() - boxes[0].center().x()) <= 1,
                    "Vertical inline marker left the text axis");
            for (int y = box.top(); y <= box.bottom(); ++y)
                require(qGray(normal.pixel(box.left(), y)) == 0
                                && qGray(normal.pixel(box.right(), y)) == 0,
                        "A nested span interrupted a vertical side border");
            for (int x = box.left(); x <= box.right(); ++x)
                require(qGray(normal.pixel(x, box.top())) == 0
                                && qGray(normal.pixel(x, box.bottom())) == 0,
                        "A vertical marker has an open end");
        }
        require(boxes[3].height() > boxes[1].height() * 3 / 2,
                "The outer border lost the second character");
        // The second cell must show the same black glyph as the plain text after it.
        const int border = (boxes[3].width() - em) / 2;
        const auto inner =
                normal.copy(boxes[3].left() + border, boxes[3].bottom() - border - em + 1, em, em);
        require(inner.copy(ink(inner)) == normal.copy(boxes[4]),
                "The nested background obscured the character");

        const auto adjacent = render(mode, 140,
                                     "<span class='box'>庚</span><br/>"
                                     "<span class='box'>蒙</span>");
        const auto columns = columnInk(adjacent.transformed(QTransform().rotate(90)));
        require(columns.size() == 2 && columns[0].height() == boxes[1].width()
                        && columns[1].height() == boxes[1].width(),
                "Markers in neighbouring columns touch");
        const auto ruby =
                render(mode, 140, "<span class='box'>庚</span>口<ruby>口<rt>一</rt></ruby>");
        const auto withRuby = columnInk(ruby);
        require(!withRuby.isEmpty() && ruby.copy(withRuby.first()) == normal.copy(boxes[1]),
                "Ruby changed an inline marker in the same column");

        const auto fills = render(mode, 180,
                                  "<span style='background:black;color:white'>口</span>"
                                  "<span style='background:black;color:white;"
                                  "font-size:0.75em'>口</span>");
        const auto large = render(mode, 180,
                                  "<span style='background:black;color:white'>口"
                                  "<span style='font-size:1.5em'>口</span></span>");
        require(ink(large).width() == em * 3 / 2, "Background clipped a larger child");
        const auto hidden = render(mode, 180,
                                   "<span style='background:black;color:white'>口"
                                   "<span style='visibility:hidden'>口</span></span>");
        require(ink(hidden).height() >= 2 * em, "Hidden text shortened a visible background");
        const auto bounds = ink(fills);
        const auto raised = render(mode, 180,
                                   "<span style='background:black;color:white'>"
                                   "<sup>一</sup>文</span>");
        require(ink(raised).left() == bounds.left(),
                "A leading superscript moved the background of its parent");
        require(bounds.width() == em
                        && ink(fills.copy(0, bounds.bottom(), fills.width(), 1)).width()
                                == em * 3 / 4,
                "Vertical inline backgrounds ignored the font size");
        const auto padded =
                ink(render(mode, 190, "<span class='box' style='padding:0 0.25em'>庚</span>"));
        require(padded.width() == boxes[1].width() + em / 2, "Vertical inline padding was lost");

        const QByteArray style =
                "<span style='border-right:0.15em solid black;padding-right:0.1em;";
        require(render(mode, 180, style + "'>文</span>")
                        == render(mode, 180, style + "text-decoration:underline'>文</span>"),
                "A vertical underline drew a second rule beside the right border");

        // White text leaves only the two rules visible in each column.
        const auto wrapped = render(
                mode, 160,
                "<span style='color:white;border-left:1px solid black;border-right:1px solid black'>"
                        + QByteArray("文").repeated(40) + "</span>");
        const auto rules = columnInk(wrapped.transformed(QTransform().rotate(90)));
        require(rules.size() >= 6 && rules.size() % 2 == 0,
                "Side borders did not continue across columns");
        for (int i = 0; i < rules.size(); i += 2)
            require(rules[i].width() == rules[i + 1].width()
                            && rules[i + 1].bottom() - rules[i].top() + 1 == boxes[1].width(),
                    "A wrapped vertical border changed width");
    }
}

// The default margins follow the writing mode. The space between two paragraphs
// and the indentation of a block are the same in vertical and horizontal text.
static void checkVerticalMargins()
{
    const auto fonts = test::readerFonts();
    // Where 月 is, seen from 日: across the lines and along the lines.
    const auto offset = [&](const QByteArray &body, bool vertical, const QJsonObject &settings) {
        test::EpubPackage package("Vertical margins", "ja");
        package.version = "3.0";
        package.spine = { "v.xhtml" };
        const auto data = test::epub(
                { { "v.xhtml",
                    "<html xmlns='http://www.w3.org/1999/xhtml' lang='ja'><head><style>body{writing-mode:"
                            + QByteArray(vertical ? "vertical-rl" : "horizontal-tb")
                            + "}li{list-style:none}</style></head><body>" + body
                            + "</body></html>" } },
                package);
        auto state = settings;
        state.insert("font_face", "Noto Serif CJK JP");
        EngineDocument reader(fonts);
        QString error;
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(900, 900), state, &error),
                qPrintable(error));
        const auto find = [&](const char *text) {
            const auto hits = reader.searchPage(QString::fromUtf8(text), 0).hits;
            require(hits.size() == 1, "Cannot find a character of the margin test");
            const auto rects = reader.rangeRects(hits.first().start, hits.first().end);
            require(rects.size() == 1, "A character of the margin test has no place");
            return QRectF(rects.first());
        };
        const auto first = find("日"), second = find("月");
        return vertical
                ? QPointF(first.center().x() - second.center().x(), second.top() - first.top())
                : QPointF(second.center().y() - first.center().y(), second.left() - first.left());
    };
    const QByteArray prose = "<p>日" + QByteArray("本").repeated(60) + "。</p><p>月"
            + QByteArray("本").repeated(60) + "。</p>";

    const struct
    {
        QByteArray body;
        bool space, indent;
        QJsonObject settings = {};
    } cases[] = {
        { "<p>日</p><p>月</p>", true, false },
        { "<h2>日</h2><h2>月</h2>", true, false },
        { "<p>日</p><blockquote>月</blockquote>", true, true },
        { "<p>日</p><ul><li>月</li></ul>", true, true },
        { "<dl><dt>日</dt><dd>月</dd></dl>", false, true },
        { prose, true, false, { { "paragraph_spacing", 200 } } },
        { prose, false, false, { { "paragraph_spacing", 0 } } },
    };

    const double line = offset("<div>日</div><div>月</div>", false, {}).x();
    const double proseLine = offset(prose, false, { { "paragraph_spacing", 0 } }).x();
    for (const auto &example : cases) {
        const auto expected = offset(example.body, false, example.settings);
        const auto actual = offset(example.body, true, example.settings);
        require((expected.x() > (example.settings.isEmpty() ? line : proseLine) * 1.2)
                                == example.space
                        && (expected.y() > 10) == example.indent,
                "The margin test has no margin to compare");
        require(qAbs(actual.x() - expected.x()) <= 3 && qAbs(actual.y() - expected.y()) <= 3,
                qPrintable(
                        QStringLiteral(
                                "A vertical margin is on the wrong side: %1,%2 instead of %3,%4 in %5")
                                .arg(actual.x())
                                .arg(actual.y())
                                .arg(expected.x())
                                .arg(expected.y())
                                .arg(QString::fromUtf8(example.body.left(40)))));
    }
}

// A full page has the same space on both sides. A short last page starts at the margin.
static void checkPageBalance()
{
    const auto fonts = test::readerFonts();
    test::EpubPackage package("Vertical page", "ja");
    package.version = "3.0";
    package.spine = { "v.xhtml" };
    const auto data =
            test::epub({ { "v.xhtml",
                           "<html xmlns='http://www.w3.org/1999/xhtml' lang='ja'><head><style>"
                           "body{writing-mode:vertical-rl}p{margin:0}</style></head><body><p>"
                                   + QByteArray("国").repeated(900) + "</p></body></html>" } },
                       package);
    bool moved = false;
    for (int width : { 900, 912, 924, 936, 948 }) {
        EngineDocument reader(fonts);
        QString error;
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(width, 900), { { "font_face", "Noto Serif CJK JP" } },
                                     &error),
                qPrintable(error));
        // The blank space on the left and the right of the text.
        const auto sides = [&](int page) {
            const auto image = reader.image(page).convertToFormat(QImage::Format_Grayscale8);
            const auto ink = [&](int x) {
                for (int y = 100; y < 800; ++y)
                    if (image.constScanLine(y)[x] < 128)
                        return true;
                return false;
            };
            int left = 0, right = 0;
            while (left < width && !ink(left))
                ++left;
            while (right < width && !ink(width - 1 - right))
                ++right;
            return QPoint(left, right);
        };
        const int last = reader.pages() - 1;
        require(last >= 1, "The balance test needs a full page");
        const auto full = sides(0), end = sides(last);
        require(qAbs(full.x() - full.y()) <= 4,
                qPrintable(QStringLiteral("A full vertical page has %1 px left and %2 px right")
                                   .arg(full.x())
                                   .arg(full.y())));
        require(end.x() > width / 4 && end.y() <= full.y(),
                "A short vertical page does not start at the margin");
        moved |= full.y() > end.y() + 4;

        const auto first = reader.searchPage(QString::fromUtf8("国"), 0).hits.value(0);
        const auto rects = reader.rangeRects(first.start, first.end);
        require(rects.size() == 1, "The first character of a vertical page has no place");
        const auto column = QRectF(rects.first());
        const double middle = width - full.y() - column.width() / 2;
        require(qAbs(column.center().x() - middle) <= column.width() / 4,
                "The first column is not where its characters are");
    }
    require(moved, "No page of the balance test had space to split");
}

// A block, table, cell or float with another direction than its page is one box on that page.
static void checkMixedBoxes()
{
    const auto fonts = test::readerFonts();
    const auto render = [&](const QByteArray &body, const QByteArray &css, const auto &inspect,
                            const QString &spacing = "off", bool footnotes = false) {
        test::EpubPackage package("Mixed boxes", "ja");
        package.version = "3.0";
        package.spine = { "m.xhtml" };
        const auto data = test::epub(
                { { "m.xhtml",
                    "<html xmlns='http://www.w3.org/1999/xhtml' lang='ja'><head><style>"
                    "p{margin:0;text-indent:0}.v{writing-mode:vertical-rl}"
                    ".h{writing-mode:horizontal-tb}"
                            + css + "</style></head><body>" + body + "</body></html>" } },
                package);
        EngineDocument reader(fonts);
        QString error;
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(600, 800),
                                     { { "font_face", "Noto Serif CJK JP" },
                                       { "vertical_justification", spacing },
                                       { "inpage_footnotes", footnotes } },
                                     &error),
                qPrintable(error));
        inspect(reader);
    };
    const auto pageOf = [](EngineDocument &reader, const char *text) {
        for (int page = 0; page < reader.pages(); ++page)
            if (!reader.searchPage(QString::fromUtf8(text), page).hits.isEmpty())
                return page;
        return -1;
    };

    // Each character occurs once. @ is the direction that crosses the page.
    // 一二 are neighbours in the box, 甲 comes before it and 乙 after it.
    const struct
    {
        const char *name, *box, *css = "";
    } cases[] = {
        { "block", "<div class='@'><p>一二三</p><p>四五六</p></div>" },
        { "paragraph", "<p class='@'>一二三</p>" },
        // A change of writing mode applies the rules twice. LeakSanitizer checks
        // that the first pass releases all four temporary pseudo-element styles.
        { "pseudo-elements", "<p class='@ d'>一二三</p>",
          ".d::before{content:'春'}.d::after{content:'秋'}"
          ".d::first-letter{color:#222}.d::first-line{color:#333}" },
        { "bordered block", "<div class='@' style='border:2px solid;padding:1em'>一二三</div>" },
        { "table", "<table class='@'><tr><td>一二</td><td>三四</td></tr></table>" },
        { "collapsed table",
          "<table class='@' style='border-collapse:collapse'><tr><td>一二</td><td>三四</td></tr>"
          "</table>" },
        { "cell", "<table><tr><td class='@'>一二三</td><td>四五</td></tr></table>" },
        { "cell of a row", "<table><tr class='@'><td>一二三</td><td>四五</td></tr></table>" },
        { "item in a cell",
          "<table><tr><td><ul><li class='@'>一二三</li></ul></td><td>四五</td></tr></table>" },
        { "caption",
          "<table><caption class='@'>一二三</caption><tr><td>四五</td><td>六</td></tr></table>" },
        { "italics", "<p class='@'><i>一二三</i></p>" },
        { "float", "<p><span class='@' style='float:left'>一二三</span>四五六</p>",
          "p{clear:both}" },
        { "float in a box", "<div class='@'><p><span style='float:left'>三</span>一二</p></div>" },
        { "inline block", "<p>四<span class='@' style='display:inline-block'>一二三</span>五</p>" },
        { "nested box", "<div class='@'><p>一二三</p><div class='#'>四五</div><p>六</p></div>" },
        { "three directions",
          "<div class='@'><p>一二</p><div class='#'>三<span class='@' "
          "style='display:inline-block'>四</span>五</div><p>六</p></div>" },
        { "drop cap", "<div class='@'><p class='d'>三一二四五</p><p>六七</p></div>",
          ".d::first-letter{float:left;font-size:2em}" },
        { "initial letter", "<div class='@'><p class='d'>三一二四五</p><p>六七</p></div>",
          ".d::first-letter{initial-letter:2}" },
        { "ruby", "<p class='@'>一二<ruby>三<rt>さん</rt></ruby></p>" },
    };

    const QString all = QStringLiteral("甲一二三四五六七乙");
    for (const bool vertical : { false, true }) {
        for (const auto &example : cases) {
            QByteArray box(example.box);
            box.replace('@', vertical ? "h" : "v").replace('#', vertical ? "v" : "h");
            const auto body = "<p>甲</p>" + box + "<p>乙</p>";
            const auto css = "body{writing-mode:"
                    + QByteArray(vertical ? "vertical-rl}" : "horizontal-tb}") + example.css;
            const auto check = [&](bool condition, const char *message) {
                require(condition,
                        qPrintable(QStringLiteral("%1 in a %2 page: %3")
                                           .arg(QLatin1String(example.name),
                                                QLatin1String(vertical ? "vertical" : "horizontal"),
                                                QLatin1String(message))));
            };
            QImage whole;
            for (const int chapters : { 0, 1 }) {
                setChapterModeOverride(chapters);
                render(body, css, [&](EngineDocument &reader) {
                    check(reader.pages() == 1, "the box did not share the page");
                    const auto image = reader.image(0);
                    if (chapters)
                        check(image == whole, "a chapter layout looks different");
                    whole = image;
                    QMap<QChar, QRect> places;
                    for (const auto character : all) {
                        if (!body.contains(QString(character).toUtf8()))
                            continue;
                        const auto hits = reader.searchPage(QString(character), 0).hits;
                        check(hits.size() == 1, "a character is missing");
                        const auto rects = reader.rangeRects(hits.first().start, hits.first().end);
                        check(rects.size() == 1, "a character has no place");
                        const auto place = rects.first();
                        check(image.rect().contains(place), "a character is outside the page");
                        check(!ink(image.copy(place)).isEmpty(), "a character is not drawn there");
                        // The ends of a selection are across its own line.
                        const auto edges =
                                reader.annotationGeometry(hits.first().start, hits.first().end);
                        const bool outside = character == u'甲' || character == u'乙';
                        const bool down = outside ? vertical : !vertical;
                        if (outside || character == u'一' || character == u'二')
                            check(edges.start.visible && edges.end.visible
                                          && edges.start.outward
                                                  == (down ? QPoint(0, -1) : QPoint(-1, 0))
                                          && edges.end.outward
                                                  == (down ? QPoint(0, 1) : QPoint(1, 0))
                                          && (down ? edges.end.first.y() - edges.start.first.y()
                                                   : edges.end.first.x() - edges.start.first.x())
                                                  > 0,
                                  "a selection has its ends on the wrong sides");
                        const auto word = reader.wordAt(place.center());
                        check(word.text.contains(character), "a tap finds another character");
                        reader.goTo(hits.first().start);
                        check(reader.page() == 0, "a position is on another page");
                        for (const auto &other : places) {
                            const auto shared = place.intersected(other);
                            check(shared.width() <= place.width() / 4
                                          || shared.height() <= place.height() / 4,
                                  "characters overlap");
                        }
                        places[character] = place;
                    }
                    const auto step = places[u'二'].center() - places[u'一'].center();
                    check(vertical ? step.x() > 2 * qAbs(step.y()) : step.y() > 2 * qAbs(step.x()),
                          "the box lost its direction");
                    const auto before = places[u'甲'], after = places[u'乙'],
                               inside = places[u'一'];
                    check(vertical ? before.left() >= inside.right() - 2
                                          && inside.left() >= after.right() - 2
                                   : before.bottom() <= inside.top() + 2
                                          && inside.bottom() <= after.top() + 2,
                          "the box is not between its neighbours");
                });
            }
        }
    }
    setChapterModeOverride(-1);

    // The border of a cell surrounds the row that it was stretched to.
    render("<table><tr><td class='v'>一</td><td>二<br/>三<br/>四</td></tr></table>",
           "table{border-spacing:0}td{border:4px solid;padding:0;vertical-align:top}",
           [&](EngineDocument &reader) {
               const auto image = reader.image(0);
               const auto area = ink(image);
               const auto dark = [&](int x) {
                   return qGray(image.pixel(x, area.bottom() - 1)) < 60;
               };
               for (int x = area.left(); x <= area.right(); ++x)
                   require(dark(x), "The border of a stretched cell is open");
           });

    // A vertical label beside a cell that is longer than a page stays on the first page.
    // The page ends between the same two lines as beside a horizontal label.
    int bottoms[2][2];
    for (const bool vertical : { false, true })
        render("<table><tr><td class='" + QByteArray(vertical ? "v" : "h")
                       + "'>一二</td><td style='width:5em'>" + QByteArray("本").repeated(75)
                       + "</td></tr></table>",
               "", [&](EngineDocument &reader) {
                   require(reader.pages() == 2
                                   && reader.searchPage(QStringLiteral("一二"), 0).hits.size() == 1,
                           "A tall row did not break between its lines");
                   for (int page = 0; page < 2; ++page)
                       bottoms[vertical][page] = ink(reader.image(page)).bottom();
               });
    require(bottoms[0][0] == bottoms[1][0] && bottoms[0][1] == bottoms[1][1],
            "A vertical label moved the page break of its row");

    // A page break in a tall row does not divide a vertical paragraph in a horizontal cell.
    for (int lines = 8; lines < 24; ++lines)
        render("<table><tr><td>" + QByteArray("<p>甲</p>").repeated(lines)
                       + "<p class='v'>一二三四五六</p></td><td style='width:5em'>"
                       + QByteArray("本").repeated(150) + "</td></tr></table>",
               "td{vertical-align:top}", [&](EngineDocument &reader) {
                   const int page = pageOf(reader, "一");
                   require(page >= 0 && reader.pages() > 1, "A tall row lost a vertical paragraph");
                   reader.go(page);
                   int bottom = 0;
                   for (const auto *character : { "一", "二", "三", "四", "五", "六" }) {
                       const auto hit =
                               reader.searchPage(QString::fromUtf8(character), page).hits.value(0);
                       const auto place = reader.rangeRects(hit.start, hit.end).value(0);
                       require(place.top() >= bottom && place.bottom() < 800
                                       && !ink(reader.image(page).copy(place)).isEmpty(),
                               "A page break divided a vertical paragraph in a cell");
                       bottom = place.top() + 1;
                   }
               });

    // A page break that the book asks for inside a crossing block divides the block.
    for (const bool vertical : { false, true })
        for (const auto *breaks :
             { "<p>一</p><p style='page-break-before:always'>二</p>",
               "<div><p style='page-break-after:always'>一</p></div><p>二</p>" })
            render("<p>甲</p><div class='" + QByteArray(vertical ? "h" : "v") + "'>" + breaks
                           + "</div><p>乙</p>",
                   vertical ? "body{writing-mode:vertical-rl}" : "", [&](EngineDocument &reader) {
                       require(pageOf(reader, "一") >= 0
                                       && pageOf(reader, "二") == pageOf(reader, "一") + 1
                                       && pageOf(reader, "乙") > 0,
                               "A page break inside a crossing block was ignored");
                   });

    const auto checkNoteLink = [](EngineDocument &reader) {
        const auto image = reader.image(0);
        for (const auto &link : reader.pageLinks()) {
            if (reader.linkDetails(link.source).label != QString::fromUtf8("返"))
                continue;
            require(!link.rectangles.isEmpty(), "Missing crossing note backlink geometry");
            const auto rect = link.rectangles.first();
            require(!ink(image.copy(rect)).isEmpty()
                            && reader.annotationTokenAt(rect.center()).text
                                    == QString::fromUtf8("返"),
                    "Crossing note backlink missed its displayed character");
            return;
        }
        require(false, "Missing crossing note backlink");
    };
    // A footnote inside a crossing block goes to the page of its reference.
    render(
            "<p id='r'>甲<a href='#n'>注</a></p><div class='v'><p>一二</p>"
            "<aside id='n' style='-cr-hint:footnote-inpage'><p>三山五嶽天地玄黃宇宙洪荒日月盈昃辰宿列張天地玄黃宇宙洪荒<a href='#r'>返</a></p></aside><p>四</p></div><p>乙</p>",
            "",
            [&](EngineDocument &reader) {
                auto *pages = ReaderFootnoteProbe::view(reader).getPageList();
                require((*pages)[0]->footnotes.length() == 1,
                        "A footnote in a crossing block became part of the text");
                const auto page = reader.image(0);
                const auto note =
                        ink(page.copy(0, page.height() / 2, page.width(), page.height() / 2));
                require(note.height() > 5 && note.width() > page.width() / 2,
                        "Crossing footnote has no visible glyph");
                checkNoteLink(reader);
                require(pageOf(reader, "一") == pageOf(reader, "四"),
                        "A note split the two surrounding paragraphs");
                require(pageOf(reader, "一") >= 0 && pageOf(reader, "四") >= 0
                                && pageOf(reader, "乙") >= 0,
                        "A crossing block with a footnote lost text");
            },
            "off", true);

    for (const QByteArray mode : { "vertical-rl", "vertical-lr" }) {
        const auto withNote = [&](const QByteArray &glyph) {
            QImage page;
            render(
                    "<p id='r'>甲<a href='#n'>注</a></p><div class='h'><p>一二</p>"
                    "<aside id='n' style='-cr-hint:footnote-inpage'><p>"
                            + glyph + "<a href='#r'>返</a></p></aside><p>四</p></div><p>乙</p>",
                    "body{writing-mode:" + mode + "}",
                    [&](EngineDocument &reader) {
                        page = reader.image(0);
                        checkNoteLink(reader);
                    },
                    "off", true);
            return page;
        };
        const QByteArray text = QByteArray("三山五嶽").repeated(8);
        require(withNote(text + "甲") != withNote(text + "乙"),
                "A crossing note failed to wrap on the vertical page of its reference");
    }
    // A styled crossing note must lay out and draw its border, padding and inline spans
    // on the referencing page's axes.
    render(
            "<p id='r'>甲<a href='#n'>注</a></p><div class='v'><p>一二</p>"
            "<aside id='n' style='-cr-hint:footnote-inpage;border:2px solid black;"
            "padding:6px 12px'><p><span style='border:1px solid black;padding:2px 4px'>三</span>"
            "山五嶽<a href='#r'>返</a></p></aside><p>四</p></div><p>乙</p>",
            "",
            [&](EngineDocument &reader) {
                const auto page = reader.image(0);
                const auto note =
                        ink(page.copy(0, page.height() / 2, page.width(), page.height() / 2));
                require(note.width() > page.width() * 3 / 4 && note.height() < page.height() / 4,
                        "Styled crossing note border painted on the wrong axes");
                checkNoteLink(reader);
            },
            "off", true);
    render(
            "<p id='r'>甲<a href='#n'>注</a></p><div class='h'><p>一二</p>"
            "<aside id='n' style='-cr-hint:footnote-inpage;border:2px solid black;"
            "padding:12px 6px'><p><span style='border:1px solid black;padding:4px 2px'>三</span>"
            "山五嶽<a href='#r'>返</a></p></aside><p>四</p></div><p>乙</p>",
            "body{writing-mode:vertical-rl}",
            [&](EngineDocument &reader) {
                const auto page = reader.image(0);
                const auto note = ink(page.copy(0, 0, page.width() / 2, page.height()));
                require(note.height() > page.height() * 3 / 4 && note.width() < page.width() / 3,
                        "Styled vertical crossing note border painted on the wrong axes");
                checkNoteLink(reader);
            },
            "off", true);
    render("<div id='lr' style='padding-block-start:48px;writing-mode:vertical-lr'><p>甲乙丙</p></div>",
           "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
               auto *doc = ReaderFootnoteProbe::view(reader).getDocument();
               auto *box = doc->getNodeById(doc->findAttrValueIndex(U"_doc_fragment_0_ lr"));
               require(box && box->getStyle()->writing_mode == css_wm_vertical_lr,
                       "Missing LR box");
               const auto style = box->getStyle();
               require(style->padding[0].value > 0 && !style->padding[1].value,
                       "Logical padding followed the parent column direction");
           });

    // Vertical cells with several columns of text stay inside their own cell, also when the
    // book asks for a table that is longer than the page.
    for (const auto *size : { "auto", "400px" })
        render("<table style='width:" + QByteArray(size) + "'><tr><td>"
                       + QByteArray("本").repeated(40) + "</td><td>" + QByteArray("字").repeated(20)
                       + "</td></tr></table>",
               "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
                   int bottom = 0, top = 10000, last = 0, found = 0;
                   for (const auto &hit : reader.searchPage(QStringLiteral("本"), 0).hits) {
                       bottom = qMax(bottom,
                                     reader.rangeRects(hit.start, hit.end).value(0).bottom());
                       ++found;
                   }
                   for (const auto &hit : reader.searchPage(QStringLiteral("字"), 0).hits) {
                       last = qMax(last, reader.rangeRects(hit.start, hit.end).value(0).bottom());
                       top = qMin(top, reader.rangeRects(hit.start, hit.end).value(0).top());
                       ++found;
                   }
                   require(found == 60 && bottom <= top && last < 800,
                           "Vertical table cells overlap");
               });

    // The margins of a crossing quote are those of its own direction.
    for (const bool vertical : { false, true }) {
        const QByteArray mode = vertical ? "h" : "v";
        const auto css =
                "body{writing-mode:" + QByteArray(vertical ? "vertical-rl}" : "horizontal-tb}");
        QImage pages[2];
        const QByteArray bodies[] = {
            "<p>甲</p><blockquote class='" + mode + "'>一二</blockquote><p>乙</p>",
            "<p>甲</p><div class='" + mode + "' style='margin:"
                    + (vertical ? "1em 40px" : "40px 1em") + "'>一二</div><p>乙</p>",
        };
        for (int i = 0; i < 2; ++i)
            render(bodies[i], css, [&](EngineDocument &reader) { pages[i] = reader.image(0); });
        require(pages[0] == pages[1], "The margins of a crossing quote depend on its page");
    }

    // A box that is longer than a page gets pages of its own and loses nothing.
    for (const bool vertical : { false, true }) {
        const QByteArray text = "<p>" + QByteArray("本").repeated(1500) + "</p>";
        render("<p>甲</p><div class='" + QByteArray(vertical ? "h" : "v") + "'><p>一二</p>" + text
                       + "<p>三</p></div><p>乙</p>",
               vertical ? "body{writing-mode:vertical-rl}" : "", [&](EngineDocument &reader) {
                   auto *pages = ReaderFootnoteProbe::view(reader).getPageList();
                   require(pages->length() > 3
                                   && css_wm_is_vertical((*pages)[0]->writing_mode) == vertical
                                   && css_wm_is_vertical((*pages)[1]->writing_mode) != vertical,
                           "A long block did not get pages in its own direction");
                   int found = 0;
                   for (int page = 0; page < reader.pages(); ++page)
                       for (const auto *character : { "甲", "一", "三", "乙" })
                           found += reader.searchPage(QString::fromUtf8(character), page)
                                            .hits.size();
                   require(found == 4, "A long block lost text");
               });
    }

    // Text beside a float can be tapped down to the end of a vertical column, and the
    // float is drawn at the place where a tap finds it.
    render("<div><span style='float:left;font-size:2em'>三</span><p>"
                   + QByteArray("本").repeated(26) + "一" + QByteArray("本").repeated(30)
                   + "</p></div>",
           "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
               for (const auto *character : { "三", "一" }) {
                   const auto text = QString::fromUtf8(character);
                   const auto hit = reader.searchPage(text, 0).hits.value(0);
                   const auto place = reader.rangeRects(hit.start, hit.end).value(0);
                   require(place.isValid() && reader.wordAt(place.center()).text.contains(text),
                           "Text beside a vertical float cannot be tapped");
                   require(!ink(reader.image(0).copy(place.adjusted(0, place.height() / 4, 0,
                                                                    -place.height() / 4)))
                                    .isEmpty(),
                           "A vertical float is not drawn at its place");
                   require(text != QStringLiteral("一") || place.bottom() > 600,
                           "The text beside the float ended too early");
               }
           });

    // A floated image in vertical text takes its width from the columns, not its height.
    render("<div><img src='DaTa:image/svg+xml,"
           "%3Csvg xmlns=%22http%3A%2F%2Fwww.w3.org/2000/svg%22 width=%2220%22 height=%22120%22%3E"
           "%3Crect width=%2220%22 height=%22120%22/%3E%3C/svg%3E' style='float:left'/><p>"
                   + QByteArray("本").repeated(60) + "</p></div>",
           "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
               const auto hits = reader.searchPage(QStringLiteral("本"), 0).hits;
               QSet<int> tops;
               int shortColumns = 0;
               for (const auto &hit : hits) {
                   const auto place = reader.rangeRects(hit.start, hit.end).value(0);
                   if (!tops.contains(place.x()) && place.y() > 100)
                       ++shortColumns;
                   tops.insert(place.x());
               }
               require(shortColumns > 0 && shortColumns <= 3,
                       qPrintable(QStringLiteral("%1 columns are shortened by a narrow image")
                                          .arg(shortColumns)));
           });

    // A cell is as long as its text, so a short phrase stays on one line.
    for (const auto *phrase : { "Hello big world", "WWWW X", "第12章 ab cd" })
        render("<table><tr><td>" + QByteArray(phrase) + "</td></tr></table>",
               "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
                   const auto text = QString::fromUtf8(phrase);
                   const auto first = reader.searchPage(text.section(' ', 0, 0), 0).hits;
                   const auto last = reader.searchPage(text.section(' ', -1), 0).hits;
                   require(!first.isEmpty() && !last.isEmpty(), "A phrase in a cell is missing");
                   require(reader.rangeRects(first.first().start, first.first().end)
                                   .value(0)
                                   .intersects(
                                           reader.rangeRects(last.first().start, last.first().end)
                                                   .value(0)
                                                   .adjusted(0, -2000, 0, 2000)),
                           "A phrase does not fit its own cell");
               });

    // The background of a float ends at its text.
    for (const auto *text : { "Hello", "花鳥風" })
        render("<div style='float:left;background:#888'>" + QByteArray(text)
                       + "</div><p>一二三</p>",
               "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
                   const auto hit = reader.searchPage(QString::fromUtf8(text), 0).hits.value(0);
                   const auto place = reader.rangeRects(hit.start, hit.end).value(0);
                   auto image = reader.image(0);
                   const int x = place.center().x();
                   require(qGray(image.pixel(place.left() + 1, place.center().y())) < 200,
                           "A float in vertical text lost its background");
                   require(qGray(image.pixel(x, place.bottom() + 150)) > 200,
                           "The background of a float runs past its text");
               });

    // Text after a wide image in the same line stays on the page.
    render("<p>一二三四五<img src='data:image/svg+xml,"
           "%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22900%22 height=%22450%22/%3E'/>"
           "甲乙丙丁戊己庚辛壬癸</p>",
           "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
               for (const QChar letter : QStringLiteral("甲乙丙丁戊己庚辛壬癸")) {
                   int height = 0;
                   for (int page = 0; page < reader.pages(); ++page)
                       for (const auto &hit : reader.searchPage(QString(letter), page).hits) {
                           reader.goTo(hit.start);
                           height = reader.rangeRects(hit.start, hit.end).value(0).height();
                       }
                   require(height > 40, "Text after an image runs off the page");
               }
           });

    // An image in a vertical table is not wider than the page and leaves room for other cells.
    render("<table><tr><td><img src='data:image/svg+xml,"
           "%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22200%22 height=%22100%22%3E"
           "%3Crect width=%22200%22 height=%22100%22/%3E%3C/svg%3E'/></td><td>乙</td></tr></table>",
           "body{writing-mode:vertical-rl}", [&](EngineDocument &reader) {
               int page = 0;
               while (page < reader.pages()
                      && reader.searchPage(QStringLiteral("乙"), page).hits.isEmpty())
                   ++page;
               require(page < reader.pages(), "The text next to an image is missing");
               const auto hit = reader.searchPage(QStringLiteral("乙"), page).hits.first();
               const auto place = reader.rangeRects(hit.start, hit.end).value(0);
               auto image = reader.image(page);
               require(image.rect().contains(place)
                               && qGray(image.pixel(place.topLeft() + QPoint(1, 1))) > 200,
                       "An image takes the room of the cell next to it");
           });

    // The author's size of a box includes its border but not its margins, in both directions.
    for (const bool vertical : { false, true }) {
        const QByteArray mode = vertical ? "h" : "v";
        render("<div class='" + mode
                       + "' style='border:4px solid;margin:10%;width:100px;height:60px'>一</div>",
               "body{writing-mode:" + QByteArray(vertical ? "vertical-rl}" : "horizontal-tb}"),
               [&](EngineDocument &reader) {
                   const auto area = ink(reader.image(0));
                   require(qAbs(3 * area.width() - 5 * area.height()) < 60,
                           "The border of a box ignores its size");
               });
    }

    // Vertical justification moves lines of text, so a page with a box keeps its spacing.
    QImage plain;
    for (const auto *spacing : { "off", "center", "expand" })
        render(
                "<p>" + QByteArray("本").repeated(80)
                        + "</p><div class='v' style='border:2px solid'>一二三</div>",
                "",
                [&](EngineDocument &reader) {
                    if (plain.isNull())
                        plain = reader.image(0);
                    require(reader.image(0) == plain, "Text moved over a crossing box");
                },
                QLatin1String(spacing));

    // Dragging the end of a selection past a short line in a box keeps that line.
    for (const bool vertical : { false, true })
        render("<div class='" + QByteArray(vertical ? "h" : "v")
                       + "'><p>春夏秋冬</p><p>花鳥</p><p>風月山川</p></div>",
               "body{writing-mode:" + QByteArray(vertical ? "vertical-rl}" : "horizontal-tb}"),
               [&](EngineDocument &reader) {
                   const auto start = reader.searchPage(QStringLiteral("春"), 0).hits.value(0);
                   const auto last = reader.searchPage(QStringLiteral("鳥"), 0).hits.value(0);
                   const auto place = reader.rangeRects(last.start, last.end).value(0);
                   const auto past = vertical ? QPoint(place.right() + 12, place.center().y())
                                              : QPoint(place.center().x(), place.bottom() + 12);
                   require(reader.annotationDragTokenAt(past, start.start, false)
                                   .text.contains(QStringLiteral("鳥")),
                           "A selection cannot end at a short line in a box");
               });

    // A vertical note keeps the place that its style gives it, outside the text.
    render("<p>甲</p><aside xmlns:epub='http://www.idpf.org/2007/ops' epub:type='footnote' "
           "class='v'>一</aside><p>乙</p>",
           "", [&](EngineDocument &reader) {
               require(reader.searchPage(QStringLiteral("甲"), 0).hits.size() == 1
                               && reader.searchPage(QStringLiteral("一"), 0).hits.isEmpty(),
                       "A vertical note moved into the text");
           });

    // initial-letter measures horizontal lines. In vertical text it stopped the program
    // when the letter was longer than its paragraph.
    render("<p class='d'>一二</p><p>三四</p>",
           "body{writing-mode:vertical-rl}.d::first-letter{initial-letter:3}",
           [&](EngineDocument &reader) {
               require(reader.pages() == 1, "A vertical initial letter added a page");
           });
}

// Each chapter has a direction of its own. V and H are the expected pages.
static void checkChapterDirections()
{
    const QByteArray vertical("writing-mode:vertical-rl"), text("<p>日本語の文章です。</p>");
    using Chapters = QList<QPair<QByteArray, QByteArray>>; // style sheet and body
    const auto directions = [](const Chapters &chapters, bool verticalMetadata = false) {
        test::EpubPackage package("Chapter directions", "ja");
        package.version = "3.0";
        QMap<QString, QByteArray> files;
        for (int i = 0; i < chapters.size(); ++i) {
            const auto name = QStringLiteral("c%1.xhtml").arg(i);
            package.spine << name;
            files[name] = "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                    + chapters[i].first + "</style></head><body>" + chapters[i].second
                    + "</body></html>";
        }
        auto data = test::epub(files, package);
        if (verticalMetadata) {
            int changed = 0;
            for (auto &file : data) {
                if (!file.contains("</metadata>"))
                    continue;
                file.replace(
                        "</metadata>",
                        "<meta name='primary-writing-mode' content='vertical-rl'/></metadata>");
                ++changed;
            }
            require(changed == 1, "Cannot add the primary writing mode");
        }
        EngineDocument reader(test::readerFonts());
        QString error, result;
        require(reader.openResources(test::memoryResources(data), test::resourceSizes(data),
                                     QSize(600, 800), {}, &error),
                qPrintable(error));
        auto *pages = ReaderFootnoteProbe::view(reader).getPageList();
        for (int i = 0; i < pages->length(); ++i)
            result += QLatin1Char(css_wm_is_vertical((*pages)[i]->writing_mode) ? 'V' : 'H');
        return result;
    };
    const auto check = [](const QString &actual, const char *expected, const char *message) {
        require(actual == QLatin1String(expected),
                qPrintable(QStringLiteral("%1: %2 instead of %3")
                                   .arg(QLatin1String(message), actual, QLatin1String(expected))));
    };
    setChapterModeOverride(0); // the whole book in one layout
    const auto body = "body{" + vertical + "}";
    check(directions({ { body, text }, { "", text }, { body, text } }), "VHV",
          "A chapter without a direction followed the other chapters");
    check(directions({ { "", text },
                       { "", text + "<div style='" + vertical + "'>" + text + "</div>" + text },
                       { "", text } }),
          "HHH", "A small vertical block left its horizontal page");
    check(directions({ { "html{" + vertical + "}", text }, { "", text } }), "VH",
          "The direction of the html element was lost");
    check(directions({ { "", text }, { "body{writing-mode:horizontal-tb}", text } }, true), "VH",
          "The direction from the metadata was lost");
    check(directions({ { "p{" + vertical + "}", text + text },
                       { "div{" + vertical + "}", "<div>" + text + text + "</div>" } }),
          "VV", "Vertical paragraphs were spread over pages");
    check(directions({ { "p{" + vertical + "}", "<h1>題</h1>" + text + text },
                       { "", "<h1>題</h1>" } }),
          "VH", "A heading without a direction spread vertical paragraphs over pages");
    check(directions({ { body, text }, { "", "" }, { body, text } }), "VV",
          "An empty chapter added a page");
    // A small table with its own direction shares the page.
    check(directions(
                  { { body,
                      text + "<table style='writing-mode:horizontal-tb'><tr><td>表</td></tr></table>"
                              + text } }),
          "V", "A small horizontal table left its vertical page");

    // A vertical chapter late in a horizontal book has pages as long as the screen is wide.
    const auto longChapter =
            qMakePair(body, "<p>" + QByteArray("日本語縦書文章").repeated(200) + "</p>");
    Chapters late(20, { "", text });
    late << longChapter;
    const auto alone = directions({ longChapter });
    require(alone.size() > 3 && directions(late) == QString(20, 'H') + alone,
            "A late vertical chapter lost columns");
    const auto block = directions(
            { { "", text + "<div style='" + vertical + "'>" + longChapter.second + "</div>" } });
    require(block == 'H' + alone, "A long vertical block lost columns");
    setChapterModeOverride(-1);
}

// Checks vertical Japanese and Chinese text: column layout, character spacing, page progression, selection, reflow, mixed writing modes and combined underline and overline.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkVerticalOrigins();
    checkChinesePunctuation();
    checkVerticalSpacing();
    checkVerticalInlineBoxes();
    checkVerticalMargins();
    checkPageBalance();
    checkMixedBoxes();
    checkChapterDirections();
    // A word with ink on every side of its advance. The last row and the
    // negative bearing must survive repeated growth and clockwise rotation.
    VerticalRotationBuffer buffer;
    buffer.include(10, 10, 56, 67);
    const unsigned char glyph[] = { 1, 2, 0, 3, 4, 0, 5, 6, 0 };
    buffer.add(glyph, 3, 2, 3, 8, 66, 0, 0, 100, 100);
    buffer.add(glyph, 3, 2, 3, 55, 9, 0, 0, 100, 100);
    require(buffer.left == 8 && buffer.top == 9 && buffer.width == 50 && buffer.height == 59,
            "Rotated glyph overhang was clipped");
    const auto *pixels = buffer.data();
    require(pixels[57 * 50] == 5 && pixels[58 * 50 + 2] == 2 && pixels[49] == 1
                    && pixels[50 + 47] == 6 && pixels[51] == 0,
            "Rotated glyph growth changed the bitmap or background");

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
        const auto longNote = QByteArray("春夏秋冬").repeated(500);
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
                QString previous = reader.position();
                for (int i = 1; i <= 2; ++i) {
                    require(i < pages->length() && !pages->get(i)->height
                                    && pages->get(i)->footnotes.length() && reader.go(i),
                            "Expected two consecutive note-only pages");
                    const auto anchor = reader.position();
                    require(!anchor.isEmpty() && anchor != previous && reader.pageStart(i) == anchor
                                    && reader.pagesOf({ anchor }).value(0, -1) == i,
                            "A note continuation lost its distinct reading position");
                    EngineDocument reopened(test::readerFonts());
                    require(reopened.openResources(test::memoryResources(book),
                                                   test::resourceSizes(book), QSize(600, 800),
                                                   reader.state(), &error)
                                    && reopened.page() == i,
                            "Reopening a note continuation returned to the wrong page");
                    if (i == 1) {
                        require(reopened.style(26, reopened.spacing()), "Cannot shrink a note");
                        auto *layout = ReaderFootnoteProbe::view(reopened).getPageList();
                        require(layout->get(0)->height && layout->get(0)->footnotes.length()
                                        && reopened.page() == 0 && reopened.position() == anchor
                                        && reopened.pagesOf({ anchor }).value(0, -1) == 0,
                                "A note continuation lost its position on a shared page");
                    }
                    previous = anchor;
                }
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
    // Both chapters fit on one page each. In chapter mode each can be page 0
    // of its own layout, so turn the page before reading the second image.
    const auto chapterImages = [](EngineDocument &reader) {
        const auto first = reader.image(reader.page());
        require(reader.turnInWindow(1), "Cannot reach the second chapter");
        const auto second = reader.image(reader.page());
        require(!reader.turnInWindow(1), "The two chapters have more than two pages");
        require(reader.turnInWindow(-1) && reader.image(reader.page()) == first,
                "Returning to the first chapter changed its layout");
        return qMakePair(first, second);
    };
    {
        // The W3C writing-mode book switches column direction in consecutive chapters.
        QString error;
        const auto horizontal = data["h.xhtml"];
        data["h.xhtml"] = chapter("vertical-lr").replace("writing-mode:", "-epub-writing-mode:");
        EngineDocument reader(test::readerFonts());
        setChapterModeOverride(1);
        require(open(reader, &error), qPrintable(error));
        setChapterModeOverride(-1);
        require(reader.partOfBook(), "Expected the first chapter to open on its own");
        const auto images = chapterImages(reader);
        const auto second = ink(images.second);
        require(ink(images.first).left() > 300, "The first chapter did not start on the right");
        require(!second.isEmpty() && second.right() < 300,
                "The next chapter kept the previous vertical column direction");
        require(reader.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Cannot prepare the whole book");
        reader.prepareFullDocumentTurn();
        require(reader.setChapterMode(false, {}, {}) && !reader.partOfBook(),
                "Cannot switch to the prepared whole book");
        require(reader.pages() == 2 && chapterImages(reader) == images,
                "Switching to the whole book changed a vertical chapter");
        data["h.xhtml"] = horizontal;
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
        data["v.xhtml"] = chapter("vertical-lr");
        data["v.xhtml"].replace("日本語縦書文章", "日</p><p>月");
        EngineDocument reader(test::readerFonts());
        require(open(reader, &error), qPrintable(error));
        const auto page = reader.image(0);
        const auto glyph = [&](const char *text) {
            checkLookup(reader, text);
            const auto hit = reader.searchPage(QString::fromUtf8(text), 0).hits.first();
            const auto box = reader.rangeRects(hit.start, hit.end).first();
            require(!ink(page.copy(box)).isEmpty(), "Vertical selection missed the painted glyph");
            return box.center().x();
        };
        const int first = glyph("日");
        require(first < page.width() / 2 && glyph("月") > first,
                "Vertical-lr columns must start on the left and advance right");
        data["v.xhtml"] = originalChapter;
    }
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
    const auto [v, h] = chapterImages(model);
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
        require(mixed.pages() == 1, "A small mixed block must share the page");
        const auto page = mixed.image(0);
        const auto lines = columnInk(page);
        require(vertical ? lines.size() > 2 : ink(page).height() > ink(page).width() / 2,
                "A mixed block did not keep its own writing direction");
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
