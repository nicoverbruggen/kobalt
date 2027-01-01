#include "support/reading_density.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/options/check_box_paint.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include "check.h"

QString referenceSearchExcerpt(QString before, const QString &match, QString after,
                               const QFont &font, const QSize &bounds)
{
    if (before.trimmed().isEmpty())
        before.clear();
    if (after.trimmed().isEmpty())
        after.clear();
    const auto html = [&] {
        const auto left =
                before.isEmpty() ? QString() : QStringLiteral("…") + before.toHtmlEscaped();
        const auto right =
                after.isEmpty() ? QString() : after.toHtmlEscaped() + QStringLiteral("…");
        return QString("<div style=\"line-height:%1%\">%2</div>")
                .arg(kobalt::ui::metrics::search::excerptLineHeight)
                .arg(left + "<b><u>" + match.toHtmlEscaped() + "</u></b>" + right);
    };
    while ((!before.isEmpty() || !after.isEmpty())
           && kobalt::ui::excerptTextHeight(html(), font, bounds.width()) > bounds.height()) {
        if (before.size() >= after.size())
            before.remove(0, before.front().isHighSurrogate() ? 2 : 1);
        else
            after.chop(after.back().isLowSurrogate() ? 2 : 1);
    }
    const auto boundary = [](QChar ch) {
        return ch.isSpace() || ch.script() == QChar::Script_Han
                || ch.script() == QChar::Script_Hiragana || ch.script() == QChar::Script_Katakana;
    };
    int start = 0;
    while (start < before.size() && !boundary(before.at(start)))
        ++start;
    while (start < before.size() && before.at(start).isSpace())
        ++start;
    before = before.mid(start);
    int end = after.size();
    while (end > 0 && !boundary(after.at(end - 1)))
        --end;
    while (end > 0 && after.at(end - 1).isSpace())
        --end;
    after.truncate(end);
    return html();
}

// A right-aligned page count sits against its slot's clip, as in the header.
// Its measured width must hold everything drawHalfSpaced paints.
void checkHalfSpacedFits()
{
    using namespace kobalt::ui;
    const auto digits = TextDigits::Tabular;
    for (const int pixels : { 18, 21, 24, 27, 30, 36 }) {
        const auto font = headerFooterFont(pixels);
        for (const auto &text : { QStringLiteral("6 / 40"), QStringLiteral("1 / 10"),
                                  QStringLiteral("38 / 400"), QStringLiteral("~120 / 999") }) {
            const int width = qCeil(halfSpacedWidth(font, text, digits));
            const QRect bounds(40, 0, 200, pixels * 2);
            const auto paint = [&](bool clip) {
                QImage image(bounds.right() + 40, bounds.height(), QImage::Format_RGB32);
                image.fill(Qt::white);
                QPainter painter(&image);
                painter.setFont(font);
                painter.setPen(Qt::black);
                if (clip)
                    painter.setClipRect(bounds);
                drawHalfSpaced(painter, bounds.right() + 1 - width, bounds, text,
                               headerFooterTextWeight(), digits);
                return image;
            };
            require(paint(true) == paint(false),
                    qPrintable(QString("Page count %1 at %2 px is wider than its measured width")
                                       .arg(text)
                                       .arg(pixels)));
        }
    }
}

// The shared Settings check box draws as the row's inline code did before it
// moved to paintCheckBox, and its tick stays inside a smaller box.
void checkSearchExcerptFit(bool privateText)
{
    QFont font("IBM Plex Sans");
    font.setPixelSize(24);
    require(kobalt::ui::needsPrivateText("match", font) == privateText,
            "Search excerpt fixture selected the wrong renderer");

    struct Hit
    {
        QString before, match, after;
    };

    const Hit hits[] = {
        { "A partial beginning with a few words ", "match", " and a few words at the end" },
        { "left ", "  two   words  ", " right" },
        { QStringLiteral("brûlant <été> & فصل "), "<b> & 50%",
          QStringLiteral(" τέλος & <fin> maintenant") },
        { QStringLiteral("Un mot : «"), QStringLiteral("réponse"), QStringLiteral("», dit-elle.") },
        { QStringLiteral("كلمات تسبق "), QStringLiteral("النص"),
          QStringLiteral("، ثم كلمات أخرى") },
        { QStringLiteral("a\tand\u00a0  b "), "M", QStringLiteral(" c\u202f d\nend") },
        { QStringLiteral(" \u00a0\t"), "alone", QStringLiteral("\u202f\n") },
        { QStringLiteral("星空🌕夜空"), QStringLiteral("月"), QStringLiteral("光🌙明亮") },
        { QStringLiteral("🌱 two 🌱 "), "same", QStringLiteral(" 🌱 two 🌱") },
        { {}, "one side", " all the context is after the match" },
        { "all the context is before the match ", "one side", {} },
        { "short ", QStringLiteral("unbroken-long-match").repeated(4), " end" },
    };
    // Chinese and Japanese context stays, without the punctuation at its outer edges.
    if (privateText) {
        const auto excerpt = kobalt::ui::fitSearchExcerpt(
                QStringLiteral("、下人が雨やみを"), QStringLiteral("待"),
                QStringLiteral("っていた。広い門の"), font, QSize(1000, 105));
        require(excerpt.contains(QStringLiteral("…下人が雨やみを<b>"))
                        && excerpt.contains(QStringLiteral("っていた。広い門の…")),
                "A Japanese search excerpt lost the text around the match");
        const auto han = kobalt::ui::fitSearchExcerpt(QStringLiteral("𠀀"), QStringLiteral("中"),
                                                      QStringLiteral("𠀁"), font, QSize(1000, 105));
        require(han.contains(QStringLiteral("…𠀀<b>")) && han.contains(QStringLiteral("</b>𠀁…")),
                qPrintable("Lost supplementary Han context in " + han));
    }
    for (const auto &hit : hits) {
        for (const auto &bounds : { QSize(102, 34), QSize(175, 76), QSize(410, 105) }) {
            const auto expected =
                    referenceSearchExcerpt(hit.before, hit.match, hit.after, font, bounds);
            const auto actual =
                    kobalt::ui::fitSearchExcerpt(hit.before, hit.match, hit.after, font, bounds);
            require(actual == expected,
                    qPrintable(QString("%1 search excerpt at %2x%3: expected %4, got %5")
                                       .arg(privateText ? "Private" : "Qt")
                                       .arg(bounds.width())
                                       .arg(bounds.height())
                                       .arg(expected, actual)));
        }
    }
}
