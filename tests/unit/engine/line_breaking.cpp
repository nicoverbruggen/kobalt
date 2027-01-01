#include "reader_inputs.h"
#include "support/qt_compat.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/extensions/paragraph_search.h"
#include <lvfntman.h>
#include <lvtextfm.h>
#include <lvtinydom.h>
#include <textlang.h>
#include <QDir>
#include <QGuiApplication>
#include <cstdio>
#include "check.h"
#include "epub_fixture.h"

struct Layout
{
    QImage image;
    QRect iterationMark;
};

// With no node the formatter must compute each break in the general loop.
// Compare that path with the same text and the document's break table.
static void checkParagraphCopy(int alignment)
{
    auto font = fontMan->GetFont(28, 400, false, css_ff_serif, lString8("Libron"));
    require(!font.isNull(), "Missing paragraph font");
    auto *language = TextLangMan::getTextLangCfg(lString32(U"en"), true);
    ldomDocument document;
    const auto *mixed = U"First fragment ends with a space ";
    for (const auto *text :
         { U" One two three four five six seven eight nine ",
           U"office fi fiction ffi ligatures typography extraordinary",
           U" “ A very long opening with a trailing space and a soft hy\u00adphen ",
           U"— “ A dialogue that can still lock spaces after its opening marks ",
           U"  A second leading space forces the general collapse loop. ",
           U"One two th\u00adree four longwordswithoutspaces and one",
           U"“Café”—one\u00a0two, three‑four and five.", U" One  two three   four five six seven ",
           U" Long words with a\u2060joiner and 日本語 ", mixed }) {
        auto *node = document.getRootNode()->insertChildText(lString32(text));
        for (bool light : { false, true }) {
            LFormattedText plain, reference;
            for (auto *block : { &plain, &reference }) {
                if (light)
                    block->requestLightFormatting();
                block->setStrut(font->getHeight(), font->getBaseline());
                const auto flags = alignment | (block == &plain ? LTEXT_FLAG_OWNTEXT : 0);
                block->AddSourceLine(text, 0, 0, 0, font.get(), language, flags, 42, 0, 0,
                                     block == &plain ? node : nullptr);
                // A second source bypasses the paragraph cache. Exercise a
                // run that ends at a collapsed space and one ending at a digit.
                if (text == mixed)
                    block->AddSourceLine(U" This second fragment  has another word 123.", 0, 0, 0,
                                         font.get(), language, flags & LTEXT_FLAG_OWNTEXT, 42, 0, 0,
                                         block == &plain ? node : nullptr);
            }
            // At 28 px, reducing the width of one space by 1% rounds down
            // to zero. Compare greedy scans on left-aligned text. Justified
            // text needs the same paragraph policy with and without a break table.
            plain.setMinSpaceCondensingPercent(100);
            reference.setMinSpaceCondensingPercent(alignment == LTEXT_ALIGN_LEFT ? 99 : 100);
            for (int width : { 74, 148, 149, 230, 49, 148 }) {
                plain.Format(width, 640);
                reference.Format(width, 640);
                require(plain.GetLineCount() > 1
                                && plain.GetLineCount() == reference.GetLineCount(),
                        "Paragraph copy changed line count");
                for (int i = 0; i < plain.GetLineCount(); ++i) {
                    const auto *a = plain.GetLineInfo(i), *b = reference.GetLineInfo(i);
                    require(a->width == b->width && a->height == b->height && a->x == b->x
                                    && a->y == b->y && a->word_count == b->word_count,
                            "Paragraph copy changed line geometry");
                    for (int j = 0; j < a->word_count; ++j) {
                        const auto &x = a->words[j], &y = b->words[j];
                        require(x.t.start == y.t.start && x.t.len == y.t.len && x.flags == y.flags
                                        && x.x == y.x && x.width == y.width,
                                "Paragraph copy changed a word or its source range");
                    }
                }
            }
        }
    }
}

// One measured character per word and one per space, independent of fonts.
// Return the word counts at the internal breaks of a 100 px paragraph.
static QVector<int> wordBreaks(const QVector<int> &widths)
{
    using namespace blaze_paragraph;
    QVector<int> advance, spaces{ 0 }, greedy{ 0 };
    int total = 0, used = 0;
    for (int i = 0; i < widths.size(); ++i) {
        if (i) {
            advance.append(total += 5);
            spaces.append(spaces.last() + 5);
            used += 5;
        }
        if (used + widths[i] > 100) {
            greedy.append(i);
            used = 0;
        }
        used += widths[i];
        advance.append(total += widths[i]);
    }
    const auto boundary = [&](int row, int slot) {
        const int word = greedy[row] - slot;
        return LineEnd{ word, word > 0 || (!row && !slot) ? 2 * word : -1, -1 };
    };
    int selected[maxLines]{};
    BalanceResult result;
    require(greedy.size() <= maxLines
                    && balance<3>(advance.constData(), advance.size(), 100, 100, spaces.constData(),
                                  5., boundary, greedy.size(), selected, result),
            "No route for measured paragraph");
    QVector<int> breaks;
    for (int i = 1; i < greedy.size(); ++i)
        breaks.append(greedy[i] - selected[i - 1]);
    return breaks;
}

static void checkParagraphSearch()
{
    using namespace blaze_paragraph;
    // The cheapest route (3, 6, 10) increases variance. The runner-up
    // reduces the worst addition per space from 25 to 22.5 pixels.
    require(wordBreaks({ 10, 10, 25, 20, 35, 35, 45, 5, 25, 5, 35 }) == QVector<int>({ 3, 6, 9 }),
            "Rejected winner hid a valid runner-up");
    require(wordBreaks({ 20, 35, 40, 15, 5, 50, 50, 5, 5, 10 }) == QVector<int>({ 2, 5, 6 }),
            "Avoiding a lone word introduced another very loose line");
    require(lineCost(6, 4, 8) > lineCost(6, 12, 8) && lineCost(6, 4, 8) == lineCost(12, 8, 8),
            "Stretch did not scale with the measured spaces");
    require(lineCost(1, 0, 5) < lineCost(20, 0, 5), "Single-word cost ignored unused width");
    // Equal costs must resolve the same way in either traversal order.
    for (bool reverse : { false, true }) {
        const Candidates origin{ 1, {}, {}, {} };
        Candidates group{};
        unsigned char parents[ranks]{};
        const Spread reference{};
        for (int i = 0; i < 6; ++i) {
            const int slot = reverse ? 5 - i : i;
            group.extend(origin, slot, slot ? 1 : 0, parents, slot ? 5 : 6, 5, reference);
        }
        require(group.size == ranks, "Missing equal-cost alternatives");
        for (int i = 0; i < ranks; ++i)
            require(parents[i] == (i + 1) * ranks, "Candidate order changed the retained routes");
    }
}

// A loose third line can be improved by changing both preceding breaks.
static void checkJustifiedParagraph()
{
    const lString32 prose(U"The old man took a seat by the window and watched the last of the "
                          U"travellers disappear into the evening mist beyond the trees.");
    auto font = fontMan->GetFont(32, 400, false, css_ff_serif, lString8("Libron"));
    require(!font.isNull(), "Missing justification font");
    auto *language = TextLangMan::getTextLangCfg(lString32(U"en"), true);
    ldomDocument document;
    const auto starts = [&](const lString32 &text, int width, int alignment, bool light,
                            bool cached, int indent = 0, bool legacy = false,
                            QVector<int> *firstWidths = nullptr) {
        LFormattedText block;
        block.GetBuffer()->balance_justified_prose = !legacy;
        if (light)
            block.requestLightFormatting();
        block.setStrut(font->getHeight(), font->getBaseline());
        block.setMinSpaceCondensingPercent(100);
        auto *node = cached ? document.getRootNode()->insertChildText(text) : nullptr;
        block.AddSourceLine(text.c_str(), text.length(), 0, 0, font.get(), language,
                            alignment | (cached ? LTEXT_FLAG_OWNTEXT : 0), 48, 0, indent, node);
        block.Format(width, 1136);
        QVector<int> result;
        for (int i = 0; i < block.GetLineCount(); ++i) {
            const auto *line = block.GetLineInfo(i);
            require(line->word_count > 0, "Empty justified line");
            result.append(line->words[0].t.start);
            if (i == 0 && firstWidths) {
                for (int j = 0; j < line->word_count; ++j)
                    firstWidths->append(line->words[j].width);
            }
            if ((alignment & LTEXT_HYPHENATE) && i + 1 < block.GetLineCount()) {
                const int next = block.GetLineInfo(i + 1)->words[0].t.start;
                const auto &last = line->words[line->word_count - 1];
                require(bool(last.flags & LTEXT_WORD_CAN_HYPH_BREAK_LINE_AFTER)
                                == (text[next - 1] != ' '),
                        "Hyphen mark disagrees with the selected line break");
            }
        }
        return result;
    };
    const auto greedy = starts(prose, 560, LTEXT_ALIGN_LEFT, false, false);
    const auto planned = starts(prose, 560, LTEXT_ALIGN_WIDTH, false, false);
    require(greedy == QVector<int>({ 0, 31, 66, 96 }) && planned == QVector<int>({ 0, 27, 59, 96 }),
            "Justification did not balance the first three lines");
    // In a narrow quotation, moving "former" down leaves nearly a whole
    // line of white space between "to" and "a".
    const lString32 narrow(U"to a former mysterious disappearance of Mademoiselle");
    // Both alternatives add at most 11 pixels to a gap. Moving "dead"
    // down lowers the cubic cost but makes adjacent lines less even.
    const lString32 dialogue(U"“There you are right,” I said. “I know no more than the dead where "
                             U"even to look for them.” Then we drifted into other matters.");
    const lString32 combined = prose + U" " + dialogue;
    const lString32 meeting(U"I got up late to superintend a little meeting");
    const lString32 guardian(
            U"“I am aware of the circumstances,” returned my guardian with a smile, "
            U"“and am sufficiently obliged.”");
    const lString32 jo(
            U"Jo, thus apostrophized, gives a slouch backward, and another slouch forward, "
            U"and another slouch to each side, and confronts the eloquent Chadband with evident "
            U"doubts of his intentions.");
    QVector<int> normal, tight;
    starts(jo, 977, LTEXT_ALIGN_WIDTH, false, false, 32, true, &normal);
    starts(jo, 974, LTEXT_ALIGN_WIDTH, false, false, 32, false, &tight);
    require(normal.size() == tight.size(), "Unexpected word count on the tightened line");
    int removed = 0;
    for (int j = 0; j < normal.size(); ++j) {
        const int difference = normal[j] - tight[j];
        require(difference == 0 || difference == 1, "A gap lost more than a pixel");
        removed += difference;
    }
    require(removed == 3 && normal.last() == tight.last(),
            "Tightening did not remove three pixels from interior spaces");
    for (bool light : { false, true }) {
        for (bool cached : { false, true }) {
            // Moving "a" down saves no adjustment on the justified lines
            // and requires taking a pixel from the last line.
            require(starts(meeting, 232, LTEXT_ALIGN_WIDTH, light, cached)
                            == QVector<int>({ 0, 17, 31 }),
                    "Tightening the last line escaped the paragraph adjustment limit");
            // The one-word second line has no gap to compare with either neighbor.
            require(starts(guardian, 338, LTEXT_ALIGN_WIDTH, light, cached, 32)
                            == QVector<int>({ 0, 19, 35, 56, 78 }),
                    "A one-word line introduced a spacing transition");
            // A 977 px measure fits this in three lines at natural spacing.
            // At 974 the first line can still fit by borrowing three pixels.
            const auto natural = starts(jo, 977, LTEXT_ALIGN_WIDTH, light, cached, 32, true);
            require(natural == QVector<int>({ 0, 61, 124 })
                            && starts(jo, 974, LTEXT_ALIGN_WIDTH, light, cached, 32) == natural
                            && starts(jo, 974, LTEXT_ALIGN_WIDTH, light, cached, 32, true).size()
                                    == 4
                            && starts(jo, 973, LTEXT_ALIGN_WIDTH, light, cached, 32).size() == 4,
                    "Paragraph tightening exceeded its budget or missed a shorter layout");
            // Natural advance is only 1887 px across two measures totalling
            // 1920 px. The word at the first break still forces a third line.
            const lString32 papa(U"“But when papa has been at the expense of educating him for it! "
                                 U"And only suppose, if he should have no fortune left him?”");
            require(starts(papa, 976, LTEXT_ALIGN_WIDTH, light, cached, 32, true)
                                    == QVector<int>({ 0, 56, 116 })
                            && starts(papa, 976, LTEXT_ALIGN_WIDTH, light, cached, 32)
                                    == QVector<int>({ 0, 60 }),
                    "The combined width of two lines hid a useful three-line plan");
            const int hyphens = LTEXT_ALIGN_WIDTH | LTEXT_HYPHENATE;
            // Two legal splits of "immediately" fit. The earlier one
            // leaves less work for the second justified line.
            const lString32 father(
                    U"“Oh! my dear father,” she cried, “come back, and write "
                    U"immediately. Consider how important every moment is, in such a case.”");
            require(starts(father, 976, hyphens, light, cached, 32, true)
                                    == QVector<int>({ 0, 59, 118 })
                            && starts(father, 976, hyphens, light, cached, 32)
                                    == QVector<int>({ 0, 57, 118 }),
                    "An earlier dictionary split within the same word was lost");
            // The dictionary allows win-dow and trav-ellers. The second
            // split would leave two consecutive lines ending in hyphens.
            require(starts(prose, 576, hyphens, light, cached, 0, true)
                                    == QVector<int>({ 0, 34, 70, 104 })
                            && starts(prose, 576, hyphens, light, cached)
                                    == QVector<int>({ 0, 34, 66, 104 }),
                    "Paragraph plan did not keep just the useful dictionary break");
            // Splitting a word that fit on the previous line can also
            // improve the following lines, even when greedy kept it whole.
            require(starts(prose, 256, hyphens, light, cached)
                            == QVector<int>({ 0, 12, 27, 42, 59, 70, 87, 104, 120 }),
                    "Paragraph plan missed a useful earlier dictionary break");
            // The cheapest path adds two splits. A runner-up ends the
            // sixth line at a whole word and removes the last split.
            require(starts(prose, 320, hyphens, light, cached)
                                    == QVector<int>({ 0, 19, 38, 54, 77, 96, 116 })
                            && starts(prose, 321, hyphens, light, cached)
                                    == starts(prose, 321, hyphens, light, cached, 0, true),
                    "The second pass introduced extra dictionary splits");
            const auto quote = starts(narrow, 312, LTEXT_ALIGN_WIDTH, light, cached);
            require(quote.size() == 4 && quote[1] == 12 && quote[2] == 23,
                    "Justification stretched two short words to avoid a single-word line");
            require(starts(dialogue, 976, LTEXT_ALIGN_WIDTH, light, cached, 32)
                            == QVector<int>({ 0, 61, 118 }),
                    "Justification made the spacing less even at a normal reading size");
            require(starts(prose, 560, LTEXT_ALIGN_WIDTH, light, cached) == planned,
                    "Paragraph plan changed with break table or light formatting");
            // At 545 px the veto keeps two very loose lines. The cheapest
            // path adds three jumps. The runner-up adds just one and
            // removes a very loose line by borrowing a single pixel.
            require(starts(combined, 545, LTEXT_ALIGN_WIDTH, light, cached, 32)
                            == QVector<int>({ 0, 31, 62, 96, 127, 161, 194, 226 }),
                    "The spacing penalty did not select the smoother runner-up");
            // A lower cubic cost must not displace a guarded six-line
            // layout with a seventh line and two more very loose lines.
            const lString32 panorama(
                    U"It was about eleven o’clock. The sun shone somewhat to the left and behind "
                    U"him and brightly lit up the enormous panorama which, rising like an "
                    U"amphitheater, extended before him in the clear rarefied atmosphere.");
            require(starts(panorama, 586, LTEXT_ALIGN_WIDTH, light, cached, 32).size() == 6,
                    "A spacing fallback displaced a shorter guarded layout");
            auto indented =
                    starts(lString32(U" ") + prose + U" ", 560, LTEXT_ALIGN_WIDTH, light, cached);
            require(indented.size() == planned.size(), "Collapsed spaces changed line count");
            for (int i = 1; i < planned.size(); ++i)
                require(indented[i] == planned[i] + 1,
                        "Collapsed spaces disabled balancing or lost source offsets");
            for (int indent : { -32, 0, 32 }) {
                for (int width : { 250, 440, 520, 600 }) {
                    const auto lines =
                            starts(prose, width, LTEXT_ALIGN_WIDTH, light, cached, indent);
                    const auto left = starts(prose, width, LTEXT_ALIGN_LEFT, false, false, indent);
                    const auto full = starts(prose, width, LTEXT_ALIGN_WIDTH, false, false, indent);
                    require(lines.size() <= left.size() && lines.size() + 1 >= left.size()
                                    && lines == full,
                            "Paragraph plan exceeded the line limit or changed source offsets");
                }
            }
        }
    }
    // At 24, 40 and 80 px this passage needs exactly three, four and six
    // pixels respectively to fit. A pixel less room must lose that break.
    const lString32 genius(U"“They say that genius is an infinite capacity for taking pains,” "
                           U"he remarked with a smile. “It’s a very bad definition, but it does "
                           U"apply to detective work.”");
    const auto originalFont = font;
    for (int size : { 24, 40, 80 }) {
        font = fontMan->GetFont(size, 400, false, css_ff_serif, lString8("Libron"));
        require(!font.isNull(), "Missing font for scaled spacing");
        const int width = size == 24 ? 732 : size == 40 ? 978 : 1953;
        const QVector<int> expected =
                size == 24 ? QVector<int>{ 0, 65, 132 } : QVector<int>{ 0, 50, 104 };
        for (bool light : { false, true }) {
            require(starts(genius, width, LTEXT_ALIGN_WIDTH, light, false, size) == expected
                            && starts(genius, width - 1, LTEXT_ALIGN_WIDTH, light, false, size)
                                    != expected
                            && starts(genius, width, LTEXT_ALIGN_WIDTH, light, false, size, true)
                                    != expected,
                    "The paragraph allowance did not follow the bounded font size");
        }
    }
    font = originalFont;
    // Cross each limit independently. The prefix has different greedy
    // and planned starts, so falling back only at the end is detectable.
    lString32 manyWords(prose), manyLines(prose), large(prose);
    for (int i = 0; i < 250; ++i)
        manyWords << U" a";
    for (int i = 0; i < 90; ++i)
        manyLines << U" WWWWWWWWWW";
    for (int i = 0; i < 115; ++i)
        large << U" iiiiiiiiiiiiiiiii";
    for (const auto &text :
         { manyWords, manyLines, large, prose + U" soft\u00adhyphen", prose + U" non\u00a0breaking",
           prose + lString32().append(90, U'W') }) {
        require(starts(text, 560, LTEXT_ALIGN_WIDTH, false, false)
                        == starts(text, 560, LTEXT_ALIGN_LEFT, false, false),
                "Unsupported paragraph did not fall back to ordinary wrapping");
    }
}

static void checkParagraphBreaks()
{
    ldomDocument document;
    auto *node = document.getRootNode()->insertChildText(lString32(U"fixture"));
    auto checkBreak = [&](const lString32 &text, const lChar32 *tag, css_line_break_t lineBreak,
                          css_word_break_t wordBreak, int position, bool allowed) {
        auto *language = TextLangMan::getTextLangCfg(lString32(tag), true);
        for (int visit = 0; visit < 2; ++visit) {
            const auto reuses = document.paragraphBreakReuses();
            const auto *breaks = document.paragraphBreaks(node, text.c_str(), text.length(),
                                                          language, lineBreak, wordBreak);
            require(breaks && (breaks[position] == LINEBREAK_ALLOWBREAK) == allowed,
                    "Cached paragraph break does not match its text, language and CSS");
            // Each case changes one input, so only the second visit reuses decisions.
            require(document.paragraphBreakReuses() == reuses + (visit == 1 ? 1u : 0u),
                    "A paragraph break lookup reused the wrong decisions");
        }
    };
    // Every request uses the same slot. Change one input at a time.
    checkBreak(U"字々字", U"ja", css_lb_loose, css_wb_normal, 1, true);
    checkBreak(U"字々字", U"ja", css_lb_strict, css_wb_normal, 1, false);
    checkBreak(U"字字字", U"ja", css_lb_strict, css_wb_normal, 1, true);
    checkBreak(U"abc", U"en", css_lb_auto, css_wb_normal, 1, false);
    checkBreak(U"abc", U"en", css_lb_auto, css_wb_break_all, 1, true);
    checkBreak(U"x a t", U"en", css_lb_auto, css_wb_normal, 4, true);
    checkBreak(U"x a t", U"pl", css_lb_auto, css_wb_normal, 4, false);
    checkBreak(U"x  y", U"en", css_lb_auto, css_wb_normal, 3, true);
    checkBreak(U"x\u00a0y", U"en", css_lb_auto, css_wb_normal, 2, false);
    checkBreak(U"x\u00a0y", U"en", css_lb_cr_loose, css_wb_normal, 2, true);
    checkBreak(U"x \u2060y", U"en", css_lb_auto, css_wb_normal, 3, false);

    // Check both sides of each shortcut against the unmodified state machine.
    // The following punctuation, combining marks and digits need the context
    // left by the preceding letters and spaces.
    const lString32 sample(U"A   word next. X a t A\u0301bb  cc\u200Ddd ee\u2060ff "
                           U"אב-Hello 42.7% xyz (abc)日本語 zz\r\nHello 🇯🇵abc "
                           U"What?!Yes! No? Next,word:foo; x.y 3.14! Hello?!  A... B,  C!—end "
                           U"words before\u2014and after  A  i K s   ab\u2e3a  end\u2e3bX Z  ");
    for (const auto *tag : { U"en", U"pl", U"cs", U"ru", U"ja" }) {
        auto *language = TextLangMan::getTextLangCfg(lString32(tag), true);
        for (auto mode : { css_wb_normal, css_wb_break_all, css_wb_keep_all }) {
            const auto *actual = document.paragraphBreaks(node, sample.c_str(), sample.length(),
                                                          language, css_lb_auto, mode);
            require(actual, "Missing paragraph break decisions");
            LineBreakContext context;
            lb_init_break_context(&context, 0x200D, nullptr);
            context.lbpLang = language->getLBProps();
            for (int i = 0; i < sample.length(); ++i) {
                const int remaining = sample.length() - i - 1;
                auto ch = sample[i];
                if (language->hasLBCharSubFunc())
                    ch = language->getLBCharSubFunc()(&context, sample.c_str(), i, remaining);
                if (mode > css_wb_break_word)
                    ch = language->getCssLbCharSub(css_lb_auto, mode, &context, sample.c_str(), i,
                                                   remaining, ch);
                require(actual[i] == lb_process_next_char(&context, ch),
                        "A line break differs from libunibreak");
            }
        }
    }
}

static void open(kobalt::EngineDocument &model, const QByteArray &content, QSize size)
{
    kobalt::test::EpubPackage dataPackage("Line breaking", "ja");
    dataPackage.version = "3.0";
    const auto data = kobalt::test::epub({ { "c.xhtml", content } }, dataPackage);
    const auto sizes = kobalt::test::resourceSizes(data);
    auto resources = kobalt::test::memoryResources(data);
    QString error;
    require(model.openResources(
                    resources, sizes, size,
                    kobalt::qt::object({ { "margin_pixels", 0 }, { "font_pixels", 32 } }), &error),
            qPrintable(error));
}

// The first book loads US patterns with the fallback two-letter suffix.
// English requires three letters, even when those patterns are already loaded.
static void checkLanguageHyphenation()
{
    const auto lines = [](const QByteArray &lang) {
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        const auto book = "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                          "html,body,p{margin:0;padding:0;text-indent:0;text-align:left}"
                          "</style></head><body><p lang='"
                + lang + "'>It turned round and swam slowly back to her.</p></body></html>";
        open(model, book, QSize(504, 480));
        require(model.setHyphenation("on"), "Cannot enable hyphenation");
        const auto hits = model.searchPage("slowly", 0).hits;
        require(hits.size() == 1, "Missing word in hyphenation sample");
        return model.rangeRects(hits.first().start, hits.first().end).size();
    };
    require(lines("id") == 2, "Fallback patterns should permit slow-ly");
    require(lines("en") == 1, "English inherited the fallback two-letter suffix");
    require(lines("id") == 2, "English changed the fallback hyphenation limits");
}

static void checkJustificationSwitch()
{
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    model.setUserStyleSheet("p { -cr-only-if: -full-featured; font-size: 2em !important; }");
    const QByteArray book =
            "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
            "html,body,p{margin:0;padding:0;text-indent:0;text-align:justify;hyphens:none}"
            "</style></head><body><p lang='en'>The old man took a seat by the window and watched "
            "the last of the travellers disappear into the evening mist beyond the trees.</p>"
            "</body></html>";
    open(model, book, QSize(560, 480));
    require(model.applyAppearance(kobalt::appearance::Patch({ { "text_alignment", "justify" } })),
            "Could not justify the default layout");
    const auto defaultPage = model.image(0);
    const auto apply = [&](bool smart) {
        require(model.applyAppearance(kobalt::appearance::Patch(
                        { { "text_alignment", "justify" }, { "smart_justification", smart } })),
                "Could not switch justification");
        return model.image(0);
    };
    const auto balanced = apply(true);
    const auto greedy = apply(false);
    require(!balanced.isNull() && !greedy.isNull() && defaultPage == greedy && balanced != greedy
                    && apply(true) == balanced,
            "Switching justification did not replace and restore the page");
    // At this width automatic hyphenation changes both versions. The
    // publisher can opt in, or the reader can override a prohibition.
    const QSize size(576, 480);
    open(model, book, size);
    const auto unbroken = apply(true);
    require(model.setHyphenation("on"), "Could not force automatic hyphenation");
    const auto hyphenated = model.image(0);
    const auto classicHyphenated = apply(false);
    require(!hyphenated.isNull() && hyphenated != unbroken && hyphenated != classicHyphenated
                    && apply(true) == hyphenated,
            "Switching justification did not restore the hyphenated paragraph");
    require(model.setHyphenation("auto") && model.image(0) == unbroken,
            "Publisher prohibition on hyphenation was ignored");
    open(model, QByteArray(book).replace("hyphens:none", "hyphens:auto"), size);
    require(model.setHyphenation("auto") && apply(true) == hyphenated
                    && apply(false) == classicHyphenated,
            "Publisher and forced automatic hyphenation disagree");
    require(model.setHyphenation("off") && apply(true) == unbroken,
            "Disabling hyphenation did not restore whole-word wrapping");
    // A word can opt out even when the paragraph allows automatic breaks.
    auto mixed = book;
    mixed.replace("hyphens:none", "hyphens:auto");
    mixed.replace("window", "<span style='hyphens:none'>window</span>");
    open(model, mixed, size);
    const auto windowLines = [&] {
        const auto hits = model.searchPage("window", 0).hits;
        require(hits.size() == 1, "Could not locate the word spanning the break");
        return model.rangeRects(hits.first().start, hits.first().end).size();
    };
    require(model.setHyphenation("auto") && !apply(true).isNull() && windowLines() == 1,
            "Automatic hyphenation split a word protected by its inline style");
    require(model.setHyphenation("on") && windowLines() == 2,
            "Forced hyphenation did not override the inline style");
    require(model.setHyphenation("off"), "Could not disable automatic hyphenation");
    // At this width "window" straddles the break. Only a supplied soft
    // hyphen allows the publisher's manual mode to split it.
    auto manual = book;
    manual.replace("hyphens:none", "-epub-hyphens:manual");
    open(model, manual, size);
    require(model.setHyphenation("auto") && !apply(true).isNull() && windowLines() == 1,
            "Manual hyphenation used a dictionary break");
    manual.replace("window", "win&#173;dow");
    open(model, manual, size);
    require(model.setHyphenation("auto") && !apply(true).isNull() && windowLines() == 2,
            "Manual hyphenation ignored the soft hyphen");
    require(model.setHyphenation("off") && windowLines() == 1,
            "A manual break defeated the reader's override");
    // On left-aligned text, even a stylesheet conditional on the engine's
    // capabilities should see the same renderer in both modes.
    require(model.applyAppearance(kobalt::appearance::Patch({ { "text_alignment", "left" } })),
            "Could not switch to left alignment");
    const auto left = model.image(0);
    require(model.applyAppearance(kobalt::appearance::Patch({ { "smart_justification", false } }))
                    && model.image(0) == left,
            "Classic justification changed CSS capabilities");
}

// A reflow reuses the break decisions of the earlier layout. Its lines must
// match the layout that computed them.
static void checkReflowReusesBreaks()
{
    const QByteArray content =
            "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
            "html,body{margin:0;padding:0}p{margin:0;text-indent:0;font-size:20px;"
            "line-height:1.25}</style></head><body>"
            "<p lang='en'>Breaking lines again after a reflow must give the same result, "
            "with non\u2011breaking hyphens, an em\u2014dash and a long "
            "word like incomprehensibilities.</p>"
            "<p lang='ja'>日本語々日本語日本語、「かな」とカナ。日本語日本語。</p>"
            "</body></html>";
    // Pages two lines tall, so the page starts follow the line breaks. The
    // first layout computes the decisions; the return to its width reuses them.
    const auto starts = [](const kobalt::EngineDocument &model) {
        QStringList result;
        for (int page = 0; page < model.pages(); ++page)
            result << model.pageStart(page);
        return result;
    };
    for (const int width : { 180, 260 }) {
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        open(model, content, QSize(width, 50));
        const auto computed = starts(model);
        require(computed.size() > 4, "The paragraphs did not span several pages");
        // A wider margin narrows the text, then the original margin restores it.
        const auto margin = [&model](int pixels) {
            return model.applyAppearance(
                    kobalt::appearance::Patch(kobalt::qt::object({ { "margin_pixels", pixels } })));
        };
        require(margin(37) && starts(model) != computed && margin(0),
                "Cannot reflow the paragraphs");
        require(starts(model) == computed,
                qPrintable(QString("Reused break decisions changed the lines at width %1")
                                   .arg(width)));
    }
}

// One line per page lets the test inspect the source offset of every wrap.
static void checkThaiWraps()
{
    auto fonts = kobalt::test::readerFonts();
    fonts.sources.bundled = fonts.sources.bundled.filter("NotoSerifThai");
    require(!fonts.sources.bundled.isEmpty(), "The Thai font fixture is missing");

    for (const bool hinted : { false, true }) {
        // Preposed vowel plus consonant, consonant pair, and two base-plus-mark pairs.
        const auto sample = hinted ? QStringLiteral("ไป\u200bพบ\u200bกิ\u200bก้\u200b")
                                   : QStringLiteral("ไปพบกิก้");
        const auto content =
                QStringLiteral("<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                               "html,body,p{margin:0;padding:0}p{font-family:'Noto Serif Thai';"
                               "font-size:32px;text-indent:0;text-align:left;line-height:1.25}"
                               "</style></head><body><p lang='th'>%1</p></body></html>")
                        .arg(sample.repeated(36))
                        .toUtf8();
        for (const int width : { 110, 128, 140 }) {
            kobalt::EngineDocument model(fonts);
            open(model, content, QSize(width, 50));
            require(model.pages() > 10, "The Thai passage did not wrap across enough pages");
            for (int page = 1; page < model.pages(); ++page) {
                bool parsed = false;
                const int offset = model.pageStart(page).section('.', -1).toInt(&parsed);
                require(parsed && offset > 0, "The Thai page start has no source offset");
                const int boundary = offset % sample.size();
                const bool valid = hinted ? boundary % 3 == 0
                                          : boundary != 1 && boundary != 5 && boundary != 7;
                require(valid,
                        qPrintable(QStringLiteral("Thai wrap at offset %1 at width %2")
                                           .arg(offset)
                                           .arg(width)));
            }
        }
    }

    // The first vowel alone is wider than the line. Every page still consumes
    // one complete group, including the final group at the paragraph end.
    const QByteArray oversized = "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                                 "html,body,p{margin:0;padding:0}p{font-family:'Noto Serif Thai';"
                                 "font-size:280px;text-indent:0;text-align:left;line-height:1.25}"
                                 "</style></head><body><p lang='th'>ไปไปไปไป</p></body></html>";
    kobalt::EngineDocument narrow(fonts);
    open(narrow, oversized, QSize(80, 440));
    require(narrow.pages() == 4, "An oversized Thai group must advance exactly one line");
    for (int page = 1; page < narrow.pages(); ++page) {
        bool parsed = false;
        const int offset = narrow.pageStart(page).section('.', -1).toInt(&parsed);
        require(parsed && offset == page * 2,
                "A narrow page must begin with a complete Thai group");
    }
}

static Layout render(const QByteArray &mode)
{
    const QByteArray content =
            QByteArray("<html xmlns='http://www.w3.org/1999/xhtml'><head><style>")
            + "html,body{margin:0;padding:0}p{margin:0;text-indent:0;font-family:'Noto Serif CJK JP';font-size:32px;line-height:1.25;line-break:"
            + mode + "}</style></head><body><p lang='ja'>日本語々日本語日本語</p></body></html>";
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    open(model, content, QSize(122, 480));
    if (mode == "strict") {
        checkReflowReusesBreaks();
        checkParagraphBreaks();
        checkParagraphCopy(LTEXT_ALIGN_LEFT);
        checkParagraphCopy(LTEXT_ALIGN_WIDTH);
        checkJustifiedParagraph();
        checkJustificationSwitch();
    }
    QVector<kobalt::SearchHit> hits;
    for (int page = 0; page < model.pages(); ++page)
        hits += model.searchPage("々", page).hits;
    require(hits.size() == 1, "Iteration mark search did not find its single source character");
    require(model.goTo(hits.first().start), "Cannot navigate to the iteration mark");
    const auto rects = model.rangeRects(hits.first().start, hits.first().end);
    require(rects.size() == 1 && !rects.first().isEmpty(),
            "Iteration mark has no single line rectangle");
    return { model.image(model.page()), rects.first() };
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Keep the narrow CSS-pixel viewport used to distinguish these two
    // line-break modes. Device-density CSS sizing has its own reader check.
    const int previousPpi = kobalt::readingPpi.exchange(96);
    checkLanguageHyphenation();
    checkParagraphSearch();
    checkThaiWraps();
    const auto strict = render("strict");
    const auto loose = render("loose");
    kobalt::readingPpi.store(previousPpi);
    if (argc > 1) {
        QDir().mkpath(QString::fromLocal8Bit(argv[1]));
        require(strict.image.save(QString::fromLocal8Bit(argv[1]) + "/strict.png"),
                "Cannot save strict layout image");
        require(loose.image.save(QString::fromLocal8Bit(argv[1]) + "/loose.png"),
                "Cannot save loose layout image");
    }
    std::printf("strict iteration mark at (%d,%d); loose at (%d,%d)\n", strict.iterationMark.x(),
                strict.iterationMark.y(), loose.iterationMark.x(), loose.iterationMark.y());
    require(loose.iterationMark.y() > strict.iterationMark.y()
                    || (loose.iterationMark.y() == strict.iterationMark.y()
                        && loose.iterationMark.x() < strict.iterationMark.x()),
            "Japanese line-break: loose did not place the iteration mark before the strict layout position");
    std::puts("PASS: Japanese strict and loose line breaking place the iteration mark differently");
}
