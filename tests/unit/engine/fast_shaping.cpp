#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "engine/blaze/extensions/word_cache.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QGuiApplication>
#include <algorithm>
#include <QTemporaryDir>
#include <koblaze.h>
#include <lvfntman.h>
#include <lvdrawbuf.h>
#include <lvrend.h>
#include <lvtextfm.h>

using kobalt::EngineDocument;

namespace {
const QSize viewport(800, 1136);

// A hit on the oldest glyph must protect it from the next eviction.
void checkGlyphEviction()
{
    const int bytes = offsetof(LVFontGlyphCacheItem, bmp) + 1;
    LVFontGlobalGlyphCache global(2 * bytes);
    LVFontLocalGlyphCache local(&global);
    auto add = [&](lChar32 value) {
        local.put(LVFontGlyphCacheItem::newItem(&local, value, 1, 1));
    };
    add(U'A');
    add(U'a');
    require(local.getByChar(U'A'), "Cannot find the oldest glyph");
    add(U'!');
    require(local.getByChar(U'A') && !local.getByChar(U'a') && local.getByChar(U'!'),
            "A recently used glyph was evicted");
    global.clear();
    require(!local.getByChar(U'!'), "Global eviction left a local glyph");
}

void checkShortRtlRuns()
{
    require(InitFontManager(lString8()), "Cannot initialize shaping fonts");
    require(fontMan->RegisterFont(lString8(KOBALT_FONT_DIRECTORY "/NotoSerifHebrew-Regular.ttf"))
                    && fontMan->RegisterFont(
                            lString8(KOBALT_FONT_DIRECTORY "/NotoNaskhArabic-Regular.ttf")),
            "Cannot register shaping fonts");
    fontMan->SetKerningMode(KERNING_MODE_HARFBUZZ);
    for (const auto &family : { "Noto Serif Hebrew", "Noto Naskh Arabic" }) {
        auto font = fontMan->GetFont(48, 400, false, css_ff_serif, lString8(family));
        require(!font.isNull() && font->getTypeFace() == lString8(family), "Wrong shaping font");
        const auto render = [&](const lString32 &text, bool measureFirst) {
            const unsigned hints = LFNT_HINT_DIRECTION_KNOWN | LFNT_HINT_DIRECTION_IS_RTL;
            lUInt16 widths[8]{};
            lUInt8 flags[8]{};
            const auto measure = [&] {
                require(font->measureText(text.c_str(), text.length(), widths, flags, 512, U'?',
                                          nullptr, 0, false, hints)
                                == text.length(),
                        "Incomplete short run");
            };
            LVColorDrawBuf buf(256, 96, 32);
            buf.Clear(0xffffff);
            buf.SetTextColor(0);
            if (measureFirst)
                measure();
            const int advance = font->DrawTextString(&buf, 0, 0, text.c_str(), text.length(), U'?',
                                                     nullptr, false, nullptr, hints);
            if (!measureFirst)
                measure();
            QByteArray result(reinterpret_cast<const char *>(widths), sizeof(widths));
            result.append(reinterpret_cast<const char *>(flags), sizeof(flags));
            result.append(QByteArray::number(advance));
            for (int y = 0; y < buf.GetHeight(); ++y)
                result.append(reinterpret_cast<const char *>(buf.GetScanLine(y)), buf.GetRowSize());
            return result;
        };
        // The first two words collide in a 64-slot cache. The marked words can
        // produce a different number of glyphs than input codepoints.
        const lString32 runs[] = { U"אר", U"בכ", U"שָׁלוֹם", U"لَا" };
        QVector<QByteArray> expected;
        for (const auto &run : runs) {
            font->clearCache();
            expected.append(render(run, false));
        }
        require(expected[0] != expected[1] || font->getTypeFace() != lString8("Noto Serif Hebrew"),
                "Colliding Hebrew words must have different glyphs");
        for (int i = 0; i < expected.size(); ++i) {
            require(render(runs[i], true) == expected[i] && render(runs[i], false) == expected[i],
                    "Reused RTL shaping changed the glyphs or their widths");
        }
    }
    ShutdownFontManager();
}

void checkFallbackChainChange()
{
    require(InitFontManager(lString8()), "Cannot initialize fallback chain fixture fonts");
    for (const char *file : { KOBALT_FONT_DIRECTORY "/InstrumentSerif-Regular.ttf",
                              KOBALT_FONT_DIRECTORY "/IBMPlexMono-Regular.ttf",
                              KOBALT_FONT_DIRECTORY "/NotoSerif-Regular.ttf" })
        require(fontMan->RegisterFont(lString8(file)),
                "Cannot register fallback chain fixture font");
    {
        fontMan->SetFallbackFontSizesAdjusted(false);
        LVFontStyleContext context{ nullptr, 0, false };
        const auto font = [&](const char *family, int features = 0) {
            auto result = fontMan->GetFont(25, 400, false, css_ff_serif, lString8(family), features,
                                           -1, false, nullptr, -1, &context);
            require(!result.isNull(), "Cannot load fallback chain fixture font");
            return result;
        };
        const auto width = [&](const LVFontRef &face, bool asFallback) {
            LVFont::glyph_info_t glyph{};
            require(face->getGlyphInfo(U'Ж', &glyph, U'?', false, asFallback),
                    "Cannot measure Ж in the fallback chain");
            return glyph.width;
        };
        const auto first = font("Instrument Serif");
        const auto mono = font("IBM Plex Mono");
        const auto serif = font("Noto Serif");
        require(!first->hasOwnGlyph(U'Ж') && mono->hasOwnGlyph(U'Ж') && serif->hasOwnGlyph(U'Ж'),
                "Ж must come from the second font in the fallback chain");
        const auto monoWidth = width(mono, false);
        const auto serifWidth = width(serif, false);
        require(monoWidth != serifWidth, "The fallback fonts must give Ж different widths");
        require(fontMan->SetFallbackFontFaces(lString8("Instrument Serif"))
                        && width(first, true) != monoWidth,
                "The fallback chain without a successor must substitute a glyph for Ж");
        require(fontMan->SetFallbackFontFaces(lString8("Instrument Serif|IBM Plex Mono"))
                        && width(first, true) == monoWidth,
                "Appending IBM Plex Mono must clear the cached miss for Ж");
        require(fontMan->SetFallbackFontFaces(lString8("Instrument Serif|Noto Serif"))
                        && width(first, true) == serifWidth,
                "A live fallback face must use the new second font after a list change");
        fontMan->SetFallbackFontSizesAdjusted(true);
        const auto warmWidth = width(first, true);
        first->setNextFallbackFont(LVFontRef());
        const auto coldWidth = width(first, true);
        require(coldWidth != serifWidth && warmWidth == coldWidth,
                "Changing fallback sizing must update the size of an already resolved successor");

        fontMan->SetFallbackFontSizesAdjusted(false);
        const auto smallCaps = font("Instrument Serif", LFNT_OT_FEATURES_P_SMCP);
        require(fontMan->SetFallbackFontFaces(lString8("IBM Plex Mono"))
                        && width(smallCaps, false) == monoWidth,
                "Small caps must use the configured fallback for Ж");
        require(fontMan->SetFallbackFontFaces(lString8("Noto Serif"))
                        && width(smallCaps, false) == serifWidth,
                "A live small-caps face must use the new fallback after a list change");
    }
    ShutdownFontManager();
}

void checkReentrantFallback()
{
    require(InitFontManager(lString8()), "Cannot initialize fallback fonts");
    for (auto path : { KOBALT_FONT_DIRECTORY "/IBMPlexSans-Regular.ttf",
                       KOBALT_FONT_DIRECTORY "/NotoSerifGeorgian-Regular.ttf",
                       KOBALT_FONT_DIRECTORY "/NotoNaskhArabic-Regular.ttf" })
        require(fontMan->RegisterFont(lString8(path)), "Cannot register a fallback fixture face");
    fontMan->SetKerningMode(KERNING_MODE_HARFBUZZ);
    fontMan->SetFallbackFontSizesAdjusted(false);
    auto font = fontMan->GetFont(48, 400, false, css_ff_sans_serif, lString8("IBM Plex Sans"));
    const lChar32 text[] = U"AشB";
    require(!font.isNull() && font->hasOwnGlyph(text[0]) && !font->hasOwnGlyph(text[1])
                    && font->hasOwnGlyph(text[2]),
            "The fallback fixture must surround one missing glyph with known glyphs");

    struct Collector : public SVGGlyphsCollector
    {
        QVector<QPair<lUInt32, bool>> adjustments;

        void addGlyph() override { adjustments.append({ _base_char, _can_adjust_from_previous }); }
    };

    const auto probe = [&](lUInt32 hints) {
        lUInt16 widths[3]{};
        lUInt8 flags[3]{};
        require(font->measureText(text, 3, widths, flags, 512, U'?', nullptr, 0, false, hints) == 3,
                "The fallback run did not measure all three characters");
        LVColorDrawBuf buffer(256, 96, 32);
        buffer.Clear(0xffffff);
        buffer.SetTextColor(0);
        const int advance =
                font->DrawTextString(&buffer, 2, 2, text, 3, U'?', nullptr, false, nullptr, hints);
        QByteArray raster(reinterpret_cast<const char *>(widths), sizeof(widths));
        raster.append(reinterpret_cast<const char *>(flags), sizeof(flags));
        raster.append(QByteArray::number(advance));
        for (int y = 0; y < buffer.GetHeight(); ++y)
            raster.append(reinterpret_cast<const char *>(buffer.GetScanLine(y)),
                          buffer.GetRowSize());

        Collector collector;
        font->DrawTextString(&buffer, 0, 0, text, 3, U'?', nullptr, false, nullptr, hints, 0, -1, 0,
                             -1, -1, &collector);
        return qMakePair(raster, collector.adjustments);
    };

    for (const bool rtl : { false, true }) {
        const lUInt32 hints = LFNT_HINT_DIRECTION_KNOWN | (rtl ? LFNT_HINT_DIRECTION_IS_RTL : 0);
        require(fontMan->SetFallbackFontFaces(lString8("Noto Naskh Arabic")),
                "Cannot set the non-reentrant fallback baseline");
        const auto expected = probe(hints);
        require(!expected.second.isEmpty() && expected.second.last().first == text[rtl ? 0 : 2]
                        && expected.second.last().second,
                "The non-reentrant run must allow adjustment after the fallback");

        for (const auto *beforePrimary : { "", "Noto Serif Georgian" }) {
            lString8 chain(beforePrimary);
            if (!chain.empty())
                chain << "|";
            chain << "IBM Plex Sans|Noto Naskh Arabic";
            require(fontMan->SetFallbackFontFaces(chain)
                            && fontMan->GetFallbackFont(48, 400, false, lString8(beforePrimary))
                                            .get()
                                    == font.get(),
                    "The fallback chain must reuse the active face");
            require(probe(hints) == expected,
                    "Reentrant fallback changed widths, pixels, or the surrounding SVG glyphs");
        }

        struct CollectorError
        {
        };

        struct ThrowingCollector : public SVGGlyphsCollector
        {
            int calls = 0;

            void addGlyph() override
            {
                ++calls;
                throw CollectorError();
            }
        } collector;

        LVColorDrawBuf buffer(256, 96, 32);
        const lUInt32 shapingHints = hints;
        bool exceptionPropagated = false;
        try {
            font->DrawTextString(&buffer, 0, 0, text, 3, U'?', nullptr, false, nullptr,
                                 shapingHints, 0, -1, 0, -1, -1, &collector);
        } catch (const CollectorError &) {
            exceptionPropagated = true;
        }
        require(exceptionPropagated && collector.calls == 1 && probe(shapingHints) == expected,
                "A throwing SVG collector must stop drawing and allow the face to shape again");
    }
    font.Clear();
    ShutdownFontManager();
}

void checkCachedWordFlags()
{
    require(InitFontManager(lString8()), "Cannot initialize word width fonts");
    for (auto path : { KOBALT_FONT_DIRECTORY "/NotoSerif-Regular.ttf",
                       KOBALT_FONT_DIRECTORY "/IBMPlexMono-Regular.ttf" })
        require(fontMan->RegisterFont(lString8(path)), "Cannot register word width font");
    fontMan->SetKerningMode(KERNING_MODE_HARFBUZZ);
    require(fontMan->SetFallbackFontFaces(lString8("IBM Plex Mono")), "Cannot set fallback");
    auto font = fontMan->GetFont(32, 400, false, css_ff_serif, lString8("Noto Serif"));
    require(!font.isNull(), "Cannot find word width font");
    const lChar32 run[] = U"read-it next/word  next/word next/word office\u00a0desk—again";
    constexpr int length = sizeof(run) / sizeof(*run) - 1;
    lUInt16 widths[length]{}, expected[length]{};
    lUInt8 flags[length]{}, reference[length]{};
    int spacing = 0;
    const auto measure = [&](int limit, lUInt16 *out, lUInt8 *bits) {
        return font->measureText(run, length, out, bits, limit, U'?', nullptr, spacing, false,
                                 LFNT_HINT_DIRECTION_KNOWN);
    };
    const bool saved = koblazeWordWidths();
    koblazeSetWordWidths(false);
    require(measure(4096, expected, reference) == length, "Incomplete word width fixture");
    koblazeSetWordWidths(true);
    // Exercise cache hits after the initial comparisons with HarfBuzz.
    for (int i = 0; i < 210; ++i)
        measure(4096, widths, flags);
    for (int fit : { 7, 10, 22, 32, length }) {
        std::fill_n(flags, length, 0xff);
        require(measure(expected[fit - 1], widths, flags) == fit
                        && std::equal(expected, expected + fit, widths)
                        && std::equal(reference, reference + fit, flags),
                "Cached word widths, flags or cutoff changed");
    }
    // A word first cached between two spaces must still measure normally
    // when the next run adds letter spacing, then switches back to pixels.
    for (int extra : { 3, 0 }) {
        spacing = extra;
        koblazeSetWordWidths(false);
        require(measure(4096, expected, reference) == length, "Incomplete letter spacing fixture");
        koblazeSetWordWidths(true);
        require(measure(4096, widths, flags) == length
                        && std::equal(expected, expected + length, widths)
                        && std::equal(reference, reference + length, flags),
                "Changing letter spacing changed cached word widths or flags");
    }
    koblazeSetWordWidths(saved);
    font.Clear();
    ShutdownFontManager();
}

void checkPairKerningRecovery()
{
    blaze::PairKerningHistory history;
    for (int i = 0; i < 16; ++i) {
        require(history.shouldTry(), "Stopped trying pair kerning before 16 attempts");
        history.record(false);
    }
    // Five successes leave 16 failures in 21 attempts. The sixth brings the
    // failure rate below three quarters, so the very next run must try again.
    for (int probe = 0; probe < 6; ++probe) {
        for (int i = 1; i < 32; ++i)
            require(!history.shouldTry(), "Probed pair kerning too early");
        require(history.shouldTry(), "Missed the pair kerning probe");
        history.record(true);
    }
    require(history.shouldTry(), "Skipped runs prevented pair kerning from recovering");
}

void checkWordCache()
{
    blaze::WordCache cache;
    const auto english = hb_language_from_string("en", -1);
    const auto turkish = hb_language_from_string("tr", -1);
    cache.selectLanguage(english);
    const auto first = cache.findOrAdd(U"ink", 3, 42);
    const auto collision = cache.findOrAdd(U"pen", 3, 42);
    require(first.inserted && collision.inserted && first.offset != collision.offset,
            "Different words with the same hash must have separate records");
    auto *original = cache.record(first.offset);
    original[blaze::word::KW_LAST_ADVANCE] = 17;

    // Grow past the initial table's load limit, then revisit both collided words.
    for (unsigned int i = 0; i < 2100; ++i) {
        const lChar32 letter = 0x3000 + i;
        cache.findOrAdd(&letter, 1, i);
    }
    for (unsigned int i = 0; i < 2100; ++i) {
        const lChar32 letter = 0x3000 + i;
        require(!cache.findOrAdd(&letter, 1, i).inserted,
                "Growing the table lost the word that triggered the rehash");
    }
    require(cache.lookup(U"ink", 3, 42) == original,
            "Growing the cache invalidated a word in the current run");
    cache.selectLanguage(turkish);
    require(!cache.lookup(U"ink", 3, 42), "A new language reused the previous language's word");
    const auto other = cache.findOrAdd(U"ink", 3, 42);
    require(other.inserted, "A new language must shape the word for itself");
    cache.record(other.offset)[blaze::word::KW_LAST_ADVANCE] = 23;
    cache.selectLanguage(english);
    const auto ink = cache.findOrAdd(U"ink", 3, 42);
    const auto pen = cache.findOrAdd(U"pen", 3, 42);
    require(!ink.inserted && !pen.inserted && ink.offset == first.offset
                    && pen.offset == collision.offset
                    && cache.record(ink.offset)[blaze::word::KW_LAST_ADVANCE] == 17,
            "Changing language and growing the table must preserve earlier word metrics");

    require(cache.lookup(U"pen", 3, 42) == cache.record(pen.offset)
                    && cache.lookup(U"ink", 3, 42) == cache.record(ink.offset)
                    && !cache.lookup(U"tip", 3, 42) && !cache.lookup(U"ink", 2, 42),
            "An exact word lookup must compare the length and every character");

    cache.glyphs().char_glyph.resize(4096);
    cache.glyphs().ascii_kern.resize(94 * 94);
    cache.glyphs().pair_kern.reserve(4096);
    cache.clear();
    require(!cache.lookup(U"ink", 3, 42), "A cleared word cache returned a hit");
    require(cache.glyphs().char_glyph.capacity() == 0 && cache.glyphs().ascii_kern.capacity() == 0
                    && cache.glyphs().pair_kern.bucket_count()
                            == blaze::WordCache::Glyphs{}.pair_kern.bucket_count(),
            "Clearing a face retained its glyph storage");

    for (const auto language : { english, turkish }) {
        cache.selectLanguage(language);
        require(cache.findOrAdd(U"ink", 3, 42).inserted,
                "Clearing the face must discard records in every language");
    }
    // A language that reaches the word limit starts a fresh cache on the next run.
    for (unsigned i = 0; i <= 50000; ++i) {
        const lChar32 letter = 0x10000 + i;
        cache.findOrAdd(&letter, 1, i);
    }
    cache.glyphs().char_advance.resize(4096);
    cache.selectLanguage(turkish);
    require(cache.language() == turkish && cache.glyphs().char_advance.capacity() == 0
                    && cache.findOrAdd(U"ink", 3, 42).inserted,
            "The word limit did not release storage and restart the selected language");
}

void open(EngineDocument &model, const QByteArray &body, const QString &face)
{
    auto files = kobalt::test::engineBook(false, 1, 1);
    files["OEBPS/c1.xhtml"] = kobalt::test::publisherHtml(body);
    const auto sizes = kobalt::test::resourceSizes(files);
    auto resources = kobalt::test::memoryResources(files);
    QString error;
    require(model.openResources(resources, sizes, viewport, { { "font_face", face } }, &error),
            qPrintable(error));
}

void open(EngineDocument &model, int characters, const QString &face)
{
    const QByteArray prose("The reader crossed the quiet room and opened the book. ");
    QByteArray body;
    int remaining = characters;
    while (remaining > 0) {
        const auto text = prose.left(qMin(remaining, prose.size()));
        body += "<p>" + text + "</p>";
        remaining -= text.size();
    }
    open(model, body, face);
}

void checkChoice(EngineDocument &model, bool expected)
{
    require(model.resourceStats().value("fast_shaping").toBool() == expected,
            "Document selected the wrong shaping path");
    model.releaseImages();
    require(!model.image(0).isNull(), "Cannot draw the shaping fixture");
    require(koblazeWordWidths() == expected && koblazePairKerning() == expected
                    && koblazeWordPairs() == expected && koblazePlainJoiner() == expected,
            "Another document changed the active shaping path");
}

void compare(EngineDocument &automatic, EngineDocument &reference)
{
    require(automatic.pages() == reference.pages(), "Conditional shaping changed page count");
    for (int page : { 0, automatic.pages() / 2, automatic.pages() - 1 }) {
        require(automatic.pageStart(page) == reference.pageStart(page),
                "Conditional shaping changed page boundaries");
        require(automatic.image(page) == reference.image(page),
                "Conditional shaping changed page pixels");
    }
}

// Long runs outside the word cache nearly always hold a pair that the
// kerning memory cannot use, such as a line break in preformatted text.
// The face then shapes them once, as a whole. The pages stay the same.
void checkLongRuns()
{
    const QByteArray line("The reader crossed the quiet room and opened the book.\n");
    const QByteArray cyrillic(u8"Съешь же ещё этих мягких французских булок, да выпей чаю. ");
    for (const auto &body : { "<pre>" + line.repeated(1200) + "</pre>",
                              ("<p>" + cyrillic.repeated(5) + "</p>").repeated(240) }) {
        EngineDocument fast(kobalt::test::readerFonts()), normal(kobalt::test::readerFonts());
        qputenv("KOBALT_FAST_SHAPING", "1");
        open(fast, body, "Libron");
        qputenv("KOBALT_FAST_SHAPING", "0");
        open(normal, body, "Libron");
        qunsetenv("KOBALT_FAST_SHAPING");
        compare(fast, normal);
    }
}

void checkExtendedLatin()
{
    // Warm the word cache past its initial shaping checks before introducing ḷ.
    // The old glyph index for ḷ was also the index for w.
    QByteArray body("<p>w a ");
    for (int word = 0; word < 853; ++word) {
        int digits = word;
        for (int i = 0; i < 5; ++i) {
            body += "abcd"[digits % 4];
            digits /= 4;
        }
        body += ' ';
    }
    body += "</p>";
    body += ("<p>" + QByteArray(u8"ḷ ").repeated(71) + "</p>").repeated(95);
    EngineDocument fast(kobalt::test::readerFonts()), normal(kobalt::test::readerFonts());
    qputenv("KOBALT_FAST_SHAPING", "1");
    open(fast, body, "Libron");
    qputenv("KOBALT_FAST_SHAPING", "0");
    open(normal, body, "Libron");
    qunsetenv("KOBALT_FAST_SHAPING");
    compare(fast, normal);
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkGlyphEviction();
    checkShortRtlRuns();
    checkFallbackChainChange();
    checkReentrantFallback();
    checkPairKerningRecovery();
    checkCachedWordFlags();
    checkWordCache();
    checkExtendedLatin();
    checkLongRuns();
    for (const auto &face : { QStringLiteral("Libron"), kobalt::test::alternateReadingFace(),
                              kobalt::test::headingReadingFace() }) {
        for (int characters : { 8000, 249999, 250000 }) {
            const bool fast = characters >= 250000;
            qunsetenv("KOBALT_FAST_SHAPING");
            EngineDocument automatic(kobalt::test::readerFonts());
            open(automatic, characters, face);
            checkChoice(automatic, fast);
            qputenv("KOBALT_FAST_SHAPING", fast ? "1" : "0");
            EngineDocument reference(kobalt::test::readerFonts());
            open(reference, characters, face);
            qunsetenv("KOBALT_FAST_SHAPING");
            compare(automatic, reference);
            if (fast) {
                qputenv("KOBALT_FAST_SHAPING", "0");
                EngineDocument normal(kobalt::test::readerFonts());
                open(normal, characters, face);
                qunsetenv("KOBALT_FAST_SHAPING");
                compare(automatic, normal);
            }
            for (auto *model : { &automatic, &reference })
                require(model->applyAppearance(
                                kobalt::appearance::Patch(QJsonObject{ { "font_pixels", 52 } }),
                                viewport),
                        "Cannot reflow shaping fixture");
            checkChoice(automatic, fast);
            compare(automatic, reference);
        }
    }
    qunsetenv("KOBALT_FAST_SHAPING");
    EngineDocument large(kobalt::test::readerFonts()), small(kobalt::test::readerFonts());
    open(large, 300000, "Libron");
    open(small, 8000, "Libron");
    checkChoice(large, true);
    checkChoice(small, false);
    checkChoice(large, true);
    large.setChapterSlices(2);
    QString error;
    require(large.showSpineItems(0, 0, &error), qPrintable(error));
    checkChoice(large, false);
    QTemporaryDir cache;
    require(cache.isValid(), "Cannot prepare shaping cache");
    const auto prepare = [&](EngineDocument &model) {
        model.setDocumentCache(cache.path(), QByteArray(64, 'a'), "fast-shaping", 1024 * 1024);
        open(model, 300000, "Libron");
    };
    {
        EngineDocument cached(kobalt::test::readerFonts());
        prepare(cached);
        require(cached.saveDocumentCache(), "Cannot save shaping cache");
    }
    {
        EngineDocument restored(kobalt::test::readerFonts());
        prepare(restored);
        require(restored.openedFromCache(), "Shaping count discarded the parsed cache");
        require(restored.resourceStats().value("shaping_text_characters").toInt() == 250000,
                "Cached shaping count was lost");
        checkChoice(restored, true);
    }
    return 0;
}
