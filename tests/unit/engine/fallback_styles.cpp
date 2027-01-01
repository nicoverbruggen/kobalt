#include "check.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"

#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTemporaryDir>

#include <lvfntman.h>
#include <lvrend.h>
#include <lvdrawbuf.h>
#include <lvstream.h>
#include <vector>

#include <cstring>

namespace {
using Run = std::pair<LVFontRef, lString32>;

std::vector<lUInt32> shapedRuns(std::initializer_list<Run> runs)
{
    LVColorDrawBuf buffer(512, 160, 32);
    buffer.Clear(0xffffff);
    buffer.SetTextColor(0);
    int x = 0;
    for (const auto &[font, text] : runs)
        x += font->DrawTextString(&buffer, x, 100 - font->getBaseline(), text.c_str(),
                                  text.length(), U'?');
    std::vector<lUInt32> pixels;
    for (int y = 0; y < buffer.GetHeight(); ++y)
        for (int x = 0; x < buffer.GetWidth(); ++x)
            pixels.push_back(buffer.GetPixel(x, y));
    return pixels;
}

std::vector<lUInt32> shapedPixels(LVFontRef font, const lString32 &text)
{
    return shapedRuns({ { font, text } });
}

void scriptFallbacks()
{
    for (const bool italic : { false, true }) {
        for (const int weight : { 400, 700 }) {
            const auto select = [&](const char *name) {
                const auto font =
                        fontMan->GetFont(48, weight, italic, css_ff_serif, lString8(name));
                require(!font.isNull() && font->getTypeFace() == name, "Missing script fixture");
                return font;
            };
            const auto libron = select("Libron");
            const auto sourcerer = select("Sourcerer");
            const auto noto = select("Noto Serif");
            const lString32 word(U"ЇжакЁж");
            require(!libron->hasOwnGlyph(U'Ж') && sourcerer->hasOwnGlyph(U'Ж')
                            && !sourcerer->hasOwnGlyph(U'Ӿ') && noto->hasOwnGlyph(U'Ӿ'),
                    "Cyrillic coverage of the fallback fixtures changed");
            require(shapedPixels(libron, word) == shapedPixels(sourcerer, word)
                            && shapedPixels(libron, word) != shapedPixels(noto, word)
                            && libron->getTextWidth(word.c_str(), word.length())
                                    == sourcerer->getTextWidth(word.c_str(), word.length()),
                    "Cyrillic fallback must preserve style and measurement");
            require(shapedPixels(libron, lString32(U"Ӿ")) == shapedPixels(noto, lString32(U"Ӿ")),
                    "Missing extended Cyrillic must continue to Noto Serif");
            const lString32 cyr(U"Жу\u0301"), greek(U"Ω"), tail(U"Ї");
            const auto mixed = cyr + greek + tail;
            require(shapedPixels(libron, mixed)
                                    == shapedRuns({ { sourcerer, cyr },
                                                    { noto, greek },
                                                    { sourcerer, tail } })
                            && libron->getTextWidth(mixed.c_str(), mixed.length())
                                    == sourcerer->getTextWidth(cyr.c_str(), cyr.length())
                                            + noto->getTextWidth(greek.c_str(), 1)
                                            + sourcerer->getTextWidth(tail.c_str(), 1),
                    "Adjacent Greek and Cyrillic clusters must use the same faces for layout and paint");
            lUInt16 widths[10]{};
            lUInt8 flags[10]{};
            const int limit = sourcerer->getTextWidth(U"іііііііі", 8) + noto->getTextWidth(U"Ω", 1);
            require(libron->measureText(U"ііііііііΩW", 10, widths, flags, limit, U'?', nullptr, 0,
                                        false)
                                    == 9
                            && widths[8] == limit,
                    "Placeholder widths must not send Greek to the Cyrillic fallback");
            require(libron->measureText(U"ЖΩ", 2, widths, flags, 1, U'?', nullptr, 0, false) == 0,
                    "No fallback glyph fits in one pixel");
        }
    }
}

// Renames a feature in the GSUB feature list, so that a test can remove one feature from a font.
QByteArray renameGsubFeature(QByteArray font, const QByteArray &from, const QByteArray &to)
{
    const auto u16 = [&font](int at) { return (quint8(font[at]) << 8) | quint8(font[at + 1]); };
    const auto u32 = [&u16](int at) { return (quint32(u16(at)) << 16) | quint32(u16(at + 2)); };
    for (int table = 0; table < u16(4); ++table) {
        const int record = 12 + 16 * table;
        if (font.mid(record, 4) != "GSUB")
            continue;
        const int gsub = int(u32(record + 8));
        const int features = gsub + u16(gsub + 6);
        for (int index = 0; index < u16(features); ++index) {
            const int tag = features + 2 + 6 * index;
            if (font.mid(tag, 4) == from)
                font.replace(tag, 4, to);
        }
    }
    return font;
}

void uncasedSmallCaps(const char *family, const lString32 &letter)
{
    const auto normal = fontMan->GetFont(64, 400, false, css_ff_serif, lString8(family), 0);
    require(!normal.isNull() && normal->getTypeFace() == lString8(family)
                    && normal->hasOwnGlyph(letter[0]),
            "Uncased small-caps fixture must contain the test letter");
    for (const int feature : { LFNT_OT_FEATURES_P_SMCP, LFNT_OT_FEATURES_P_C2SC }) {
        const auto caps = fontMan->GetFont(64, 400, false, css_ff_serif, lString8(family), feature);
        require(!caps.isNull(), "Cannot load uncased small-caps fixture");
        require(caps->getTextWidth(letter.c_str(), 1) == normal->getTextWidth(letter.c_str(), 1),
                "Small caps changed the width of an uncased letter");
        require(shapedPixels(caps, letter) == shapedPixels(normal, letter),
                "Small caps changed the shape of an uncased letter");
    }
}

void embeddedSmallCaps()
{
    const auto directory = kobalt::test::readerAssets().file("fonts").toUtf8();
    const auto fonts = LVOpenDirectory(lString8(directory.constData()));
    constexpr int document = 71, fragment = 3;
    const lString8 family("Chapter Display");
    require(fontMan->RegisterDocumentFont(document, fonts,
                                          lString32(U"InstrumentSerif-Regular.ttf"), family, 400,
                                          css_fwd_normal, false, fragment),
            "Cannot register scoped embedded font");
    const auto normal = fontMan->GetFont(64, 400, false, css_ff_serif, family, 0, document, false,
                                         nullptr, fragment);
    const auto small = fontMan->GetFont(48, 500, false, css_ff_serif, family, 0, document, false,
                                        nullptr, fragment);
    const auto caps = fontMan->GetFont(64, 400, false, css_ff_serif, family,
                                       LFNT_OT_FEATURES_P_SMCP, document, false, nullptr, fragment);
    require(!normal.isNull() && !small.isNull() && !caps.isNull() && caps->getTypeFace() == family,
            "Cannot load embedded small-caps fixture");
    require(shapedPixels(caps, lString32(U"book")) == shapedPixels(small, lString32(U"BOOK")),
            "Faux small caps changed the embedded face");
    require(shapedPixels(caps, lString32(U"cafe\u0301"))
                    == shapedPixels(small, lString32(U"CAFE\u0301")),
            "An accent left the embedded small-caps run");
    require(caps->getTextWidth(U"book", 4) == small->getTextWidth(U"BOOK", 4)
                    && caps->getTextWidth(U"book", 4) != normal->getTextWidth(U"book", 4),
            "Faux small-caps layout did not use the smaller embedded capitals");
    require(shapedPixels(caps, lString32(U"BOOK")) == shapedPixels(normal, lString32(U"BOOK")),
            "Faux small caps changed full-size capitals");
    require(shapedPixels(caps, lString32(U"ω")) == shapedPixels(normal, lString32(U"ω")),
            "Faux small caps changed the fallback for a missing character");

    const lString8 nativeFamily("Book Small Caps");
    require(fontMan->RegisterDocumentFont(document, fonts, lString32(U"NotoSerif-Regular.ttf"),
                                          nativeFamily, 400, css_fwd_normal, false, fragment),
            "Cannot register the embedded native small-caps font");
    const auto fromNative =
            fontMan->GetFont(64, 400, false, css_ff_serif, nativeFamily, LFNT_OT_FEATURES_P_SMCP,
                             document, false, nullptr, fragment);
    const auto nativeNormal = fontMan->GetFont(64, 400, false, css_ff_serif, nativeFamily, 0,
                                               document, false, nullptr, fragment);
    const auto nativeSmall = fontMan->GetFont(48, 500, false, css_ff_serif, nativeFamily, 0,
                                              document, false, nullptr, fragment);
    require(!fromNative.isNull() && !nativeNormal.isNull() && !nativeSmall.isNull(),
            "Cannot load the native small-caps fixture");
    const auto native = shapedPixels(fromNative, lString32(U"book"));
    require(native != shapedPixels(nativeNormal, lString32(U"book"))
                    && native != shapedPixels(nativeSmall, lString32(U"BOOK")),
            "Embedded OpenType small caps did not use the font's substitutions");
    const lString8 mixedFamily("Mixed script small caps");
    require(fontMan->RegisterDocumentFont(document, fonts,
                                          lString32(U"ebook-core/NV_Palatium-Regular.ttf"),
                                          mixedFamily, 400, css_fwd_normal, false, fragment),
            "Cannot register the embedded mixed-script font");
    const auto mixed =
            fontMan->GetFont(64, 400, false, css_ff_serif, mixedFamily, LFNT_OT_FEATURES_P_SMCP,
                             document, false, nullptr, fragment);
    const auto reduced = fontMan->GetFont(48, 500, false, css_ff_serif, mixedFamily, 0, document,
                                          false, nullptr, fragment);
    require(!mixed.isNull() && !reduced.isNull(), "Cannot load mixed-script font instances");
    require(shapedPixels(mixed, lString32(U"ωб")) == shapedPixels(reduced, lString32(U"ΩБ")),
            "Latin small caps suppressed Greek and Cyrillic synthesis");
    require(shapedPixels(mixed, lString32(U"ω\u0301"))
                    == shapedPixels(reduced, lString32(U"Ω\u0301")),
            "A combining accent lost its synthetic small-cap base");
    require(shapedPixels(mixed, lString32(U"book")) != shapedPixels(reduced, lString32(U"BOOK")),
            "Latin small caps were synthesized in a font with native Latin substitutions");

    // All small caps in a font with 'smcp' but no 'c2sc' use the font's own small caps.
    QTemporaryDir patched;
    require(patched.isValid(), "Cannot create the patched font folder");
    QFile source(kobalt::test::readerAssets().file("fonts/NotoSerif-Regular.ttf"));
    require(source.open(QIODevice::ReadOnly), "Cannot read the native small-caps font");
    const auto withoutC2sc = renameGsubFeature(source.readAll(), "c2sc", "c2sx");
    QFile target(patched.filePath("NoC2sc.ttf"));
    require(target.open(QIODevice::WriteOnly) && target.write(withoutC2sc) == withoutC2sc.size(),
            "Cannot write the patched font");
    target.close();
    const auto patchedFonts = LVOpenDirectory(lString8(patched.path().toUtf8().constData()));
    const lString8 smcpOnlyFamily("Small caps without c2sc");
    require(fontMan->RegisterDocumentFont(document, patchedFonts, lString32(U"NoC2sc.ttf"),
                                          smcpOnlyFamily, 400, css_fwd_normal, false, fragment),
            "Cannot register the font without c2sc");
    const auto allCaps =
            fontMan->GetFont(64, 400, false, css_ff_serif, smcpOnlyFamily, LFNT_OT_FEATURES_P_C2SC,
                             document, false, nullptr, fragment);
    const auto smcpOnly =
            fontMan->GetFont(64, 400, false, css_ff_serif, smcpOnlyFamily, LFNT_OT_FEATURES_P_SMCP,
                             document, false, nullptr, fragment);
    const auto smcpPlain = fontMan->GetFont(64, 400, false, css_ff_serif, smcpOnlyFamily, 0,
                                            document, false, nullptr, fragment);
    require(!allCaps.isNull() && !smcpOnly.isNull() && !smcpPlain.isNull(),
            "Cannot load the font without c2sc");
    const auto folded = shapedPixels(allCaps, lString32(U"BOOK"));
    require(folded != shapedPixels(smcpPlain, lString32(U"BOOK")),
            "All small caps left capitals at full size");
    require(folded == shapedPixels(smcpOnly, lString32(U"book")),
            "All small caps did not use the font's own small caps");
    fontMan->UnregisterDocumentFonts(document);
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    require(model.initializeFonts(), "Cannot initialize fallback styles");
    require(fontMan->RegisterFont(lString8(kobalt::test::readerAssets()
                                                   .file("fonts/InstrumentSerif-Regular.ttf")
                                                   .toUtf8()
                                                   .constData())),
            "Cannot register the primary font for fallback checks");
    fontMan->SetFallbackFontSizesAdjusted(false);

    struct Sample
    {
        const char *family;
        const char *stem;
        lChar32 glyph;
        bool italics;
    };

    for (const auto &sample :
         { Sample{ "Sourcerer", "Sourcerer", U'Ж', true },
           Sample{ "Noto Serif", "NotoSerif", U'Ω', true },
           Sample{ "Noto Naskh Arabic", "NotoNaskhArabic", U'ع', false },
           Sample{ "Noto Serif Hebrew", "NotoSerifHebrew", U'ש', false },
           Sample{ "Noto Serif Armenian", "NotoSerifArmenian", U'Հ', false },
           Sample{ "Noto Serif Georgian", "NotoSerifGeorgian", U'ქ', false },
           Sample{ "Noto Serif Devanagari", "NotoSerifDevanagari", U'ह', false },
           Sample{ "Noto Serif Bengali", "NotoSerifBengali", U'ব', false },
           Sample{ "Noto Serif Tamil", "NotoSerifTamil", U'த', true },
           Sample{ "Noto Serif Thai", "NotoSerifThai", U'ภ', false } }) {
        require(fontMan->SetFallbackFontFaces(lString8(kobalt::fallbackFontFaces)),
                "Cannot select production fallback chain");
        for (const bool italic : { false, true }) {
            if (italic && !sample.italics) {
                continue;
            }
            for (const bool bold : { false, true }) {
                const auto style =
                        bold ? (italic ? "BoldItalic" : "Bold") : (italic ? "Italic" : "Regular");
                const auto expectedFile = QString("%1-%2.ttf").arg(sample.stem, style);
                lString8 filename;
                int index = -1, family = -1;
                bool math = false, emojis = false;
                require(fontMan->getFontFileNameAndFaceIndex(Utf8ToUnicode(sample.family), bold,
                                                             italic, filename, index, family, math,
                                                             emojis)
                                && QFileInfo(QString::fromUtf8(filename.c_str())).fileName()
                                        == expectedFile,
                        qPrintable("Renderer did not select " + expectedFile));
                bool inCatalog = false;
                for (const auto &entry : model.fontCatalog()) {
                    if (entry.family == sample.family) {
                        for (const auto &file : entry.files) {
                            inCatalog |= QFileInfo(file).fileName() == expectedFile;
                        }
                    }
                }
                require(inCatalog, qPrintable("Font picker omitted " + expectedFile));
                const auto direct = fontMan->GetFont(64, bold ? 700 : 400, italic, css_ff_serif,
                                                     lString8(sample.family));
                const auto primary = fontMan->GetFont(64, bold ? 700 : 400, italic, css_ff_serif,
                                                      lString8("Instrument Serif"));
                require(!direct.isNull() && !primary.isNull(), "Cannot create styled fonts");
                const auto expected = direct->getGlyph(sample.glyph);
                const auto actual = primary->getGlyph(sample.glyph);
                require(expected && actual && actual->bmp_width == expected->bmp_width
                                && actual->bmp_height == expected->bmp_height
                                && actual->bmp_pitch == expected->bmp_pitch
                                && actual->advance == expected->advance
                                && actual->origin_x == expected->origin_x
                                && actual->origin_y == expected->origin_y
                                && std::memcmp(actual->bmp, expected->bmp,
                                               expected->bmp_pitch * expected->bmp_height)
                                        == 0,
                        qPrintable("Missing-glyph fallback lost the requested style: "
                                   + expectedFile));
            }
        }
    }
    require(fontMan->SetFallbackFontFaces(lString8(kobalt::fallbackFontFaces)),
            "Cannot restore production fallback order");
    for (const bool bold : { false, true }) {
        const auto primary = fontMan->GetFont(64, bold ? 700 : 400, false, css_ff_serif,
                                              lString8("Instrument Serif"));
        const auto arabic = fontMan->GetFont(64, bold ? 700 : 400, false, css_ff_serif,
                                             lString8("Noto Naskh Arabic"));
        const lString32 word(U"العربية");
        const auto joined = shapedPixels(arabic, word);
        require(joined
                        != shapedPixels(arabic,
                                        lString32(U"ا\u200cل\u200cع\u200cر\u200cب\u200cي\u200cة")),
                "Arabic shaping reference did not distinguish joined letters");
        require(shapedPixels(primary, word) == joined,
                "Production fallback order lost Arabic joining or the requested weight");
    }
    const auto primary =
            fontMan->GetFont(64, 400, false, css_ff_serif, lString8("Instrument Serif"));
    const auto math = fontMan->GetFont(64, 400, false, css_ff_serif, lString8("Noto Sans Math"));
    const auto cjk = fontMan->GetFont(64, 400, false, css_ff_serif, lString8("Noto Serif CJK JP"));
    require(shapedPixels(primary, lString32(U"∀∂∇")) == shapedPixels(math, lString32(U"∀∂∇")),
            "Mathematical symbols fell through to a text or CJK font");
    require(shapedPixels(primary, lString32(U"漢")) == shapedPixels(cjk, lString32(U"漢")),
            "CJK text lost its covering fallback font");
    const auto semibold =
            fontMan->GetFont(64, 600, false, css_ff_serif, lString8("Instrument Serif"));
    const auto bold = fontMan->GetFont(64, 700, false, css_ff_serif, lString8("Instrument Serif"));
    require(!semibold.isNull() && !bold.isNull(), "Cannot create weighted fallback fixtures");
    const lString32 markers(U"庚蒙側");
    require(shapedPixels(semibold, markers) == shapedPixels(primary, markers)
                    && shapedPixels(bold, markers) != shapedPixels(primary, markers),
            "Bundled CJK fallback must add strokes only from bold onwards");
    require(shapedPixels(semibold, lString32(U"ABC")) != shapedPixels(primary, lString32(U"ABC")),
            "The CJK weight rule changed synthetic Latin semibold");
    const int savedBase = LVRendGetBaseFontWeight();
    LVRendSetBaseFontWeight(380);
    const auto lightBold =
            fontMan->GetFont(64, 680, false, css_ff_serif, lString8("Noto Serif CJK JP"));
    const auto lightPrimary =
            fontMan->GetFont(64, 680, false, css_ff_serif, lString8("Instrument Serif"));
    const auto lightFallback = shapedPixels(lightPrimary, markers);
    LVRendSetBaseFontWeight(savedBase);
    const auto normalPrimary =
            fontMan->GetFont(64, 680, false, css_ff_serif, lString8("Instrument Serif"));
    require(lightFallback != shapedPixels(normalPrimary, markers),
            "A primary font reused its fallback after the base weight changed");
    const auto normalBase =
            fontMan->GetFont(64, 680, false, css_ff_serif, lString8("Noto Serif CJK JP"));
    require(!lightBold.isNull() && !normalBase.isNull()
                    && shapedPixels(lightBold, markers) != shapedPixels(normalBase, markers)
                    && shapedPixels(normalBase, markers) == shapedPixels(cjk, markers),
            "CJK bold lost the base weight adjustment or reused a cached weight");
    const auto cjkSemibold =
            fontMan->GetFont(64, 600, false, css_ff_serif, lString8("Noto Serif CJK SC"));
    const lString32 arabicWord(U"العربية");
    require(!cjkSemibold.isNull()
                    && shapedPixels(cjkSemibold, arabicWord) == shapedPixels(semibold, arabicWord)
                    && shapedPixels(cjkSemibold, arabicWord) != shapedPixels(primary, arabicWord),
            "A CJK reading font lost the requested weight for Arabic fallback");
    const auto emoji = fontMan->GetFont(64, 400, false, css_ff_serif, lString8("Noto Emoji"));
    for (const lString32 &text :
         { lString32(U"\U0001F600"), lString32(U"\U0001F468\u200D\U0001F469\u200D\U0001F467"),
           lString32(U"\U0001F1E7\U0001F1EA"), lString32(U"\u2764\uFE0F") })
        require(shapedPixels(primary, text) == shapedPixels(emoji, text),
                "Emoji did not use the emoji font");
    require(shapedPixels(primary, lString32(U"\u260E")) == shapedPixels(cjk, lString32(U"\u260E"))
                    && shapedPixels(primary, lString32(U"\u260E"))
                            != shapedPixels(emoji, lString32(U"\u260E")),
            "The emoji font replaced a symbol of the CJK font");
    require(shapedPixels(primary, lString32(U"\u260E\uFE0F"))
                    == shapedPixels(primary, lString32(U"\u260E")),
            "A variation selector moved a symbol to the emoji font");
    require(shapedPixels(primary, lString32(U"\uF7A1")) == shapedPixels(cjk, lString32(U"?")),
            "An unknown character is not a question mark");
    scriptFallbacks();
    uncasedSmallCaps("Noto Serif Hebrew", lString32(U"ש"));
    uncasedSmallCaps("Noto Serif Devanagari", lString32(U"ह"));
    embeddedSmallCaps();
    puts("PASS: production fallback styles, Arabic joining, mathematical symbols, CJK text and emoji");
}
