#include "reader_inputs.h"
#include "support/qt_compat.h"
#include "engine/blaze/adapter/engine_document.h"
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
static void checkParagraphCopy()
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
                const auto flags = LTEXT_ALIGN_WIDTH | (block == &plain ? LTEXT_FLAG_OWNTEXT : 0);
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
            // to zero. This exercises the general line scan at the same widths.
            plain.setMinSpaceCondensingPercent(100);
            reference.setMinSpaceCondensingPercent(99);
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
        checkParagraphCopy();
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
