#include "support/diagnostics.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "support/reading_density.h"
#include "ui/controls/buttons.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/rows.h"
#include "ui/controls/options.h"
#include "ui/controls/sliders.h"
#include "ui/controls/page_scrubber.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "assets/assets.h"
#include "assets/font_catalog.h"
#include "reader_inputs.h"
#include "font_fixtures.h"
#include "app/reader/controllers/overlay_manager.h"
#include "app/reader/views/opening.h"
#include "app/reader/views/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include "host_presentation.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include <QFileInfo>
#include <QFontInfo>
#include <QFontDatabase>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QLabel>
#include <QLineEdit>
#include <QDir>
#include <QTemporaryDir>
#include <QFile>
#include "storage/reader_storage.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/panels/bookmark_list.h"
#include "app/reader/panels/dictionary_panel.h"
#include "app/reader/settings/dictionaries_page.h"
#include "app/reader/panels/link_panel.h"
#include "hosts/kobo/common/browser_handoff.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/reader/panels/chapter_graph.h"
#include "app/reader/panels/choice_screen.h"
#include "app/library/library_view.h"
#include <QScrollBar>
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QPointer>
#include <QPaintEvent>
#include <QPainter>
#include <QAbstractTextDocumentLayout>
#include <QTextLayout>
#include <QTextBlock>
#include <QtMath>
#include <QKeyEvent>
#include <QProgressBar>
#include <QTouchEvent>
#include <QWindow>
#include <private/qeventpoint_p.h>
#include <QRawFont>
#include <cstdio>
#include <cstdlib>
#include "check.h"
#include "ui_private_text.h"

class PaintCountingButton : public kobalt::ui::Button
{
public:
    using Button::Button;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        Button::paintEvent(event);
    }
};

class PaintCountingCaptionButton : public kobalt::ui::CaptionButton
{
public:
    using CaptionButton::CaptionButton;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        CaptionButton::paintEvent(event);
    }
};

class PaintCountingOption : public kobalt::ui::DescribedOption
{
public:
    using DescribedOption::DescribedOption;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        DescribedOption::paintEvent(event);
    }
};

class PaintCountingListRow : public kobalt::ui::ListRow
{
public:
    using ListRow::ListRow;
    int paints = 0;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        ++paints;
        ListRow::paintEvent(event);
    }
};

class StyleCountingObserver : public QObject
{
public:
    int changes = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::StyleChange)
            ++changes;
        return false;
    }
};

class PaintCountingObserver : public QObject
{
public:
    int paints = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            ++paints;
        return false;
    }
};

class PaintCountingPanel : public kobalt::ui::Panel
{
public:
    QRegion painted;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        painted += event->region();
        Panel::paintEvent(event);
    }
};

// Checks the production controls in pixels: geometry, borders, themes, labels, sliders, dictionary rendering and paging.
// Releases dismissed content while preserving fonts, temporary hides and fresh reopening.
void dismissedContent()
{
    using namespace kobalt;
    QWidget host;
    host.resize(1072, 1448);
    host.show();
    QImage image(600, 800, QImage::Format_RGB32);
    image.fill(Qt::white);
    reader::AppearancePreview preview(&host);
    preview.resize(400, 600);
    {
        reader::AppearancePreview::Content content;
        content.page = image.size();
        content.bodyHeight = image.height();
        content.body = image;
        content.header = image;
        content.footer = image;
        preview.setContent(content);
    }
    preview.show();
    preview.grab();
    require(!image.isDetached(), "Appearance preview did not retain its test image");
    preview.hide();
    preview.clear();
    require(image.isDetached(), "Dismissed appearance preview retained its image");

    reader::SettingsPanel settings(&host, {});
    settings.show();
    settings.settingsTabButtons[int(reader::SettingsPage::Styling)]->click();
    {
        StyleSample sample;
        sample.spreads = { { image, image } };
        sample.crops = { image };
        sample.details = { image };
        settings.setStylingSample(reader::SettingsPanel::AdvancedText::WordSpacing, sample);
    }
    require(!image.isDetached(), "Styling did not retain its test sample");
    settings.hide();
    require(image.isDetached(), "Closed Settings retained Styling sample images");

    ui::PrivateRichText rich;
    const auto font = ui::interfaceFont(28);
    rich.setFont(font);
    const QString html =
            QStringLiteral("<p>A long definition with several lines of text.</p>").repeated(80);
    rich.setHtml(html);
    rich.layout(300, 200);
    require(rich.pages() > 1 && !rich.lineRectangles().isEmpty(), "Rich text fixture is empty");
    rich.clear();
    require(rich.lineRectangles().isEmpty() && rich.height() == 0 && rich.font() == font,
            "Rich text clear retained layout or discarded its font");
    rich.setHtml(html);
    rich.layout(300, 200);
    require(rich.pages() > 1, "Cleared rich text cannot lay out new content");

    DictionaryPanel dictionary(&host);
    DictionaryResult result;
    result.received = result.restored = true;
    result.html = html;
    dictionary.open("word", result, QRect(100, 100, 30, 30));
    auto *definition =
            static_cast<ui::PagedText *>(dictionary.findChild<QWidget *>("dictionaryDefinition"));
    require(definition && definition->pages() > 1, "Dictionary fixture is not paginated");
    const int definitionPages = definition->pages();
    definition->setPage(1);
    host.hide();
    host.show();
    require(definition->pages() == definitionPages && definition->page() == 1,
            "Temporary reader hide discarded its dictionary");
    dictionary.dismiss();
    require(definition->pages() == 1 && definition->page() == 0,
            "Dismissed dictionary retained its definition");
    dictionary.open("word", result, QRect(100, 100, 30, 30));
    require(definition->pages() == definitionPages, "Dictionary failed to reopen the same content");
    host.hide();
    dictionary.dismiss();
    host.show();
    require(definition->pages() == 1, "Dictionary dismissal while the reader hid retained text");

    LinkPanel link(&host);
    LinkDetails details;
    details.kind = LinkKind::Footnote;
    details.html = html;
    link.open(details, QRect(100, 100, 30, 30));
    auto *note = static_cast<ui::PagedText *>(link.findChild<QWidget *>("linkText"));
    require(note && note->pages() > 1, "Footnote fixture is not paginated");
    const int notePages = note->pages();
    host.hide();
    host.show();
    require(note->pages() == notePages, "Temporary reader hide discarded its footnote");
    link.dismiss();
    require(note->pages() == 1 && note->page() == 0, "Dismissed footnote retained its text");
    link.open(details, QRect(100, 100, 30, 30));
    require(note->pages() == notePages, "Footnote failed to reopen the same content");
}

// The original search row measured the full label again after removing each
// character. Keep that simple rule as the reference for the faster fitter.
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
    int start = 0;
    while (start < before.size() && !before.at(start).isSpace())
        ++start;
    while (start < before.size() && before.at(start).isSpace())
        ++start;
    before = before.mid(start);
    int end = after.size();
    while (end > 0 && !after.at(end - 1).isSpace())
        --end;
    while (end > 0 && after.at(end - 1).isSpace())
        --end;
    after.truncate(end);
    return html();
}

QImage referenceTint(QImage mask, const QColor &ink)
{
    QPainter painter(&mask);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(mask.rect(), ink);
    painter.end();
    return mask;
}

QRect visibleInk(const QImage &image)
{
    QRect ink;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(image.pixel(x, y)))
                ink |= QRect(x, y, 1, 1);
    return ink;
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
void checkCheckBox()
{
    using namespace kobalt::ui;
    const QColor ink(Qt::black), paper(Qt::red);
    const auto canvas = [] {
        QImage image(96, 96, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        return image;
    };
    for (const bool checked : { false, true }) {
        const QRect box(24, 24, px(48), px(48));
        auto shared = canvas(), previous = canvas();
        {
            QPainter painter(&shared);
            painter.setRenderHint(QPainter::Antialiasing);
            paintCheckBox(painter, box, checked, ink, paper);
        }
        {
            // The inline drawing in DescribedOption::paintEvent at 792bbcb8.
            QPainter painter(&previous);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRectF track = QRectF(box).adjusted(1, 1, -1, -1);
            painter.setPen(QPen(ink, px(2)));
            painter.setBrush(checked ? ink : paper);
            painter.drawRect(track);
            if (checked) {
                painter.setPen(QPen(paper, px(4), Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
                QPolygonF check;
                check << QPointF(box.left() + px(11), box.top() + px(24))
                      << QPointF(box.left() + px(21), box.top() + px(34))
                      << QPointF(box.left() + px(37), box.top() + px(14));
                painter.drawPolyline(check);
            }
        }
        require(shared == previous,
                checked ? "The shared check box changed the checked Settings box"
                        : "The shared check box changed the empty Settings box");
    }
    // The Modes cells draw a 36 pixel box. Nothing, the tick included, draws
    // outside it.
    const QRect box(30, 30, 36, 36);
    auto image = canvas();
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        paintCheckBox(painter, box, true, ink, paper);
    }
    bool redInside = false;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = image.pixel(x, y);
            if (box.contains(x, y))
                redInside = redInside || (qRed(pixel) > 200 && qGreen(pixel) < 60);
            else
                require(pixel == qRgb(255, 255, 255),
                        "The 36 pixel check box drew outside its box");
        }
    require(redInside, "The 36 pixel check box drew no tick");
}

void checkWrappedLineTint()
{
    using namespace kobalt::ui;
    const auto font = interfaceFont(28);
    const QString text = QStringLiteral("Text size");
    require(needsPrivateText(text, font), "Wrapped line tint fixture needs the private renderer");
    const auto line = renderPrivateText(text, font);
    require(!line.image.isNull(), "Private label produced no coverage mask");

    const QColor darkInk = themeColors(true).secondaryInk;
    const QColor lightInk = themeColors(false).secondaryInk;
    const auto first = tintedPrivateText(line.image, darkInk);
    for (const auto &ink :
         { darkInk, lightInk, QColor(53, 81, 127, 1), QColor(53, 81, 127, 128) }) {
        const auto expected = referenceTint(line.image, ink);
        require(tintedPrivateText(line.image, ink) == expected, "Cached tint changed glyph pixels");

        QImage frame(230, 75, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::transparent);
        auto actual = frame;
        {
            QPainter painter(&frame);
            painter.drawImage(line.origin + QPoint(0, line.lineAscent), expected);
        }
        {
            QPainter painter(&actual);
            painter.setFont(font);
            painter.setPen(ink);
            drawWrappedInterfaceText(painter, actual.rect(), text);
        }
        require(actual == frame, "Wrapped label changed the tint or placement of its line");
    }
    require(first.constBits() == tintedPrivateText(line.image, darkInk).constBits(),
            "Repainting the label in its original theme allocated another tinted line");
    auto differentMask = line.image.copy();
    differentMask.fill(Qt::transparent);
    differentMask.setPixelColor(0, 0, Qt::black);
    require(tintedPrivateText(differentMask, darkInk) == referenceTint(differentMask, darkInk),
            "Another mask of the same size reused the previous line's ink");

    QImage oversized(2049, 256, QImage::Format_ARGB32_Premultiplied);
    oversized.fill(Qt::black);
    const auto large = tintedPrivateText(oversized, darkInk);
    require(large == referenceTint(oversized, darkInk), "Oversized tint changed glyph pixels");
    require(large.constBits() != tintedPrivateText(oversized, darkInk).constBits(),
            "Tint larger than the private layout cache was retained");
    require(first.constBits() == tintedPrivateText(line.image, darkInk).constBits(),
            "Oversized tint evicted the cached label");
}

void checkPrivateTextDrawing()
{
    using namespace kobalt::ui;
    const auto font = interfaceFont(32);
    const QString text = QStringLiteral("Glyphs");
    const auto line = renderPrivateText(text, font);
    const auto raw = visibleInk(line.image);
    const int baseline = -line.origin.y();
    require(!raw.isEmpty() && raw.bottom() >= baseline + qMax(1, (baseline - raw.top()) / 10),
            "Optical drawing fixture needs a descender");
    require(interfaceInkBounds(text, font) == raw.translated(line.origin),
            "Private ink bounds lost the glyph origin");
    const QRect area(9, 7, 165, 68);
    const QRect clip(3, 4, 163, 80);
    const auto alignment = Qt::AlignRight | Qt::AlignBottom;
    for (int alpha : { 255, 1, 0, 128, 1 }) {
        const QColor color(45, 95, 127, alpha);
        const auto tinted = referenceTint(line.image, color);
        const QRect ink = visibleInk(tinted);
        QRect cached;
        const auto shared = tintedPrivateText(line.image, color);
        require(tintedPrivateText(line.image, color, &cached).constBits() == shared.constBits()
                        && cached == ink,
                "Requesting optical bounds missed the cached tint or measured the raw mask");

        enum Placement { LineBox, Optical, SharedBaseline };

        for (const auto mode : { LineBox, Optical, SharedBaseline }) {
            QImage expected(190, 86, QImage::Format_ARGB32_Premultiplied);
            expected.fill(Qt::transparent);
            QImage actual = expected;
            int y = area.bottom() + 1 - line.image.height();
            if (mode != LineBox && !ink.isEmpty()) {
                int last = ink.bottom();
                if (mode == SharedBaseline && baseline > ink.top()
                    && last >= baseline + qMax(1, (baseline - ink.top()) / 10))
                    last = baseline - 1;
                y = qRound(area.top() + area.height() / 2.0 - (ink.top() + last + 1) / 2.0);
            }
            {
                QPainter painter(&expected);
                painter.setClipRect(clip.intersected(area));
                painter.drawImage(QPoint(area.right() + 1 - line.advance, y), tinted);
            }
            {
                QPainter painter(&actual);
                painter.setFont(font);
                painter.setPen(color);
                painter.setClipRect(clip);
                if (mode == LineBox)
                    drawInterfaceText(painter, area, text, alignment);
                else if (mode == Optical)
                    drawOpticalPrivateText(painter, area, text, alignment);
                else
                    drawSegmentPrivateText(painter, area, text, alignment);
            }
            require(actual == expected,
                    qPrintable(QString("Private label differs at alpha %1, mode %2")
                                       .arg(alpha)
                                       .arg(mode)));
        }
    }

    // A thin antialiased edge can disappear at low opacity. Whole-mask
    // bounds cannot stand in for the bounds of the paint-ready image.
    QImage sparse(6, 5, QImage::Format_ARGB32_Premultiplied);
    sparse.fill(Qt::transparent);
    sparse.setPixelColor(0, 0, QColor(0, 0, 0, 1));
    sparse.setPixelColor(3, 2, Qt::black);
    QRect bounds;
    tintedPrivateText(sparse, QColor(25, 50, 75, 1), &bounds);
    require(bounds == QRect(3, 2, 1, 1), "An invisible edge moved the optical center");

    WholeLineLabel excerpt;
    const QString rtl = QStringLiteral("עברית");
    excerpt.setFont(font);
    excerpt.setText(QStringLiteral("<div><b><u>%1</u></b><br>second</div>").arg(rtl));
    excerpt.setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const QVector<QPair<int, int>> emphasis{ { 0, int(rtl.size()) } };
    const auto metrics = measurePrivateTextLayout(rtl, font, emphasis,
                                                  PrivateTextEmphasis::FontFace, Qt::RightToLeft);
    const auto rendered = renderPrivateText(rtl, font, 0, emphasis, emphasis,
                                            PrivateTextEmphasis::FontFace, Qt::RightToLeft);
    excerpt.resize(220, metrics.lineHeight + 9);
    const QColor ink(63, 84, 129, 91);
    auto palette = excerpt.palette();
    palette.setColor(QPalette::Window, Qt::white);
    palette.setColor(QPalette::WindowText, ink);
    excerpt.setPalette(palette);
    excerpt.setAutoFillBackground(true);
    QImage expected(excerpt.size(), QImage::Format_ARGB32_Premultiplied);
    expected.fill(Qt::white);
    QImage actual = expected;
    excerpt.render(&actual);
    QPainter painter(&expected);
    painter.translate(0, (excerpt.height() - metrics.lineHeight) / 2.0);
    painter.drawImage(QPointF(excerpt.width() - metrics.advance + rendered.origin.x(),
                              metrics.lineAscent + rendered.origin.y()),
                      referenceTint(rendered.image, ink));
    painter.end();
    require(actual == expected,
            "Whole-line excerpt changed RTL placement, baseline, tint or last complete line");
}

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

static void checkPreparedOpeningFonts()
{
    using namespace kobalt;
    using namespace kobalt::ui;
    QTemporaryDir directory;
    const auto fonts = directory.filePath("fonts");
    const auto &installed = test::readerAssets();
    require(directory.isValid(), "Cannot create the opening font fixture");
    const auto faces = test::copyOpeningFontFixture(installed.root(), directory.path());
    require(!faces.isEmpty(), "Cannot copy the opening font fixture");
    const auto manifest = directory.filePath("manifest.json");
    qint64 faceBytes = 0;
    for (const auto &name : faces)
        faceBytes += QFileInfo(fonts + '/' + name).size();
    AssetBundle bundle(directory.path(), QStringLiteral(KOBALT_VERSION),
                       AssetBundle::Verification::Explicit);
    require(bundle.verify(), "Cannot verify the opening font fixture");
    const auto prepared = readOpeningFonts(bundle);
    require(bool(prepared), "Cannot prepare the verified opening faces");
    AssetBundle other(directory.path(), QStringLiteral(KOBALT_VERSION),
                      AssetBundle::Verification::Explicit);
    require(other.verify(), "Cannot verify the second owner of the same path");
    setPreparedOpeningFonts(other, prepared);
    require(!initializeOpeningFonts(other), "Another bundle accepted prepared faces");
    setPreparedOpeningFonts(bundle, prepared);
    for (const auto &name : faces)
        require(QFile::rename(fonts + '/' + name, fonts + '/' + name + ".away"),
                "Cannot move a prepared face");
    require(initializeOpeningFonts(bundle), "Opening reread a prepared face");
    bool changed = true;
    require(initializeInterfaceFonts(bundle, &changed) && !changed,
            "Full init reread or replaced the opening faces");
    require(privateInterfaceFontBytes() == faceBytes,
            "Full init did not keep the seven interface faces from the prepared bytes");
    for (const auto &name : faces) {
        auto font = name.startsWith("Instrument") ? brandFont(24)
                : name.contains("Mono")           ? chromeFont(24)
                                                  : interfaceFont(24);
        font.setBold(name.contains("Bold"));
        font.setItalic(name.contains("Italic"));
        const auto sample = renderPrivateText("Kobalt", font);
        require(!sample.image.isNull() && !sample.missingGlyphs,
                "Private text lost its prepared face");
    }
    require(privateInterfaceFontBytes() == faceBytes,
            "Private text did not reuse exactly the seven prepared faces");
    for (const auto &name : faces)
        require(QFile::rename(fonts + '/' + name + ".away", fonts + '/' + name),
                "Cannot restore a prepared face");

    bundle.invalidate();
    setPreparedOpeningFonts(bundle, prepared);
    require(!initializeOpeningFonts(bundle) && !initializeInterfaceFonts(bundle),
            "USB invalidation left fonts ready");
    const QString relative = "fonts/IBMPlexSans-Regular.ttf";
    QFile changedFace(directory.filePath(relative));
    require(changedFace.open(QIODevice::Append) && changedFace.write("x") == 1,
            "Cannot alter the font fixture");
    changedFace.close();
    require(!bundle.verify() && !initializeInterfaceFonts(bundle),
            "A corrupt required face passed verification or full initialization");
    auto document = storage::readJsonFile(manifest, 64 * 1024).object;
    auto entries = document.value("files").toArray();
    require(changedFace.open(QIODevice::ReadOnly), "Cannot read changed face");
    const auto bytes = changedFace.readAll();
    for (int i = 0; i < entries.size(); ++i) {
        auto entry = entries[i].toObject();
        if (entry.value("path").toString() == relative) {
            entry["size"] = bytes.size();
            entry["sha256"] = QString::fromLatin1(
                    QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
            entries[i] = entry;
            break;
        }
    }
    document["files"] = entries;
    require(storage::writeJson(manifest, document) && bundle.verify(),
            "Cannot verify changed manifest");
    setPreparedOpeningFonts(bundle, prepared);
    require(!initializeOpeningFonts(bundle),
            "A later verification accepted a stale prepared result");
    setPreparedOpeningFonts(bundle, readOpeningFonts(bundle));
    require(initializeInterfaceFonts(bundle, &changed) && changed,
            "Full init missed a changed face");
    require(initializeInterfaceFonts(bundle, &changed) && !changed,
            "Unchanged full init replaced faces");
}

// A panel can be built on its own before the reader attaches all the others.
void overlayStack()
{
    using kobalt::reader::OverlayManager;
    using kobalt::reader::OverlayPiece;
    QWidget window;
    QWidget bar(&window);
    QWidget nested(&bar);
    QString built;
    OverlayPiece<QWidget> first{ [&] {
        built += QLatin1Char('A');
        first.adopt(new QWidget(&window));
    } };
    OverlayPiece<QWidget> second{ [&] {
        built += QLatin1Char('B');
        second.adopt(new QWidget(&window));
    } };
    OverlayManager overlays(
            [&] {
                using Role = OverlayManager::Role;
                using Removal = OverlayManager::Removal;
                OverlayManager::Inventory inventory;
                inventory.add({
                        { second.built(), Role::Panel, Removal::Controls },
                        { first.built(), Role::Panel, Removal::Controls },
                });
                return inventory;
            },
            [&](OverlayManager::Stack &stack) {
                stack.panel(first);
                stack.anchor(&nested);
                stack.panel(second);
                stack.anchor(&bar);
            });
    require(!overlays.popupVisible() && !overlays.inputBarrier() && !overlays.blocksRebuild(window)
                    && !overlays.inVisiblePopup(&bar),
            "An unbuilt panel intercepted input or blocked a rebuild");
    overlays.raisePopups();
    require(overlays.builtPieces() == 0 && built.isEmpty(), "Looking up overlays built a widget");
    auto *piece = first.get();
    const QRect geometry(9, 11, 40, 60);
    piece->setGeometry(geometry);
    overlays.stackPiece(window, *piece);
    require(!second.built() && overlays.builtPieces() == 1, "Restacking built another panel");
    require(window.children().indexOf(piece) < window.children().indexOf(&bar)
                    && piece->geometry() == geometry,
            "Restacking missed the next sibling or changed panel geometry");
    overlays.attachPanels();
    overlays.attachPanels();
    require(built == QStringLiteral("AB") && overlays.builtPieces() == 2,
            "Attaching panels rebuilt a widget or counted a fixed anchor");
    overlays.stackPiece(window, *second.built());
    piece->raise();
    overlays.stackPiece(window, *piece);
    const auto &children = window.children();
    require(children.indexOf(piece) < children.indexOf(second.built())
                    && children.indexOf(second.built()) < children.indexOf(&bar),
            "Restacking skipped a built panel before the fixed anchor");

    auto teardown = overlays.teardown();
    teardown.hideAndDisconnect(&window);
    first.reset();
    second.reset();
    teardown.destroy();
    require(overlays.builtPieces() == 0, "Panel count survived teardown");
    overlays.attachPanels();
    require(built == QStringLiteral("ABAB") && overlays.builtPieces() == 2,
            "The rebuild lost the panel construction order");
}

// A feature can add a dialog and its child without changing the window or manager.
void featureOverlays()
{
    using kobalt::reader::OverlayManager;
    using kobalt::ui::ModalOverlay;
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;

    struct Feature
    {
        QPointer<ModalOverlay> dialog;
        QPointer<QWidget> child;

        void open(QWidget &window)
        {
            dialog = new ModalOverlay(&window);
            child = new QWidget(dialog);
            dialog->dismissed = [this] { dialog->hide(); };
            dialog->show();
        }

        void addOverlays(OverlayManager::Inventory &inventory) const
        {
            inventory.add({
                    { dialog.data(), Role::Popup, Removal::Dialogs },
                    { child.data(), Role::Control, Removal::Controls },
            });
        }

        void detach()
        {
            dialog->dismissed = {};
            dialog.clear();
            child.clear();
        }
    } feature;

    QWidget window;
    QWidget notice(&window);
    ModalOverlay busy(&window);
    busy.setInputBarrier(false);
    QPointer<QWidget> prompt;
    QPointer<ModalOverlay> lower;
    OverlayManager overlays(
            [&] {
                OverlayManager::Inventory inventory;
                inventory.add({
                        { &notice, Role::PassiveNotice, Removal::Retained },
                        { &busy, Role::BusyNotice, Removal::Retained },
                        { prompt.data(), Role::BookPrompt, Removal::Retained },
                        { lower.data(), Role::Popup, Removal::Dialogs },
                });
                feature.addOverlays(inventory);
                return inventory;
            },
            [](OverlayManager::Stack &) {});
    window.show();
    busy.show();
    require(overlays.popupVisible() && !overlays.inputBarrier() && !overlays.blocksRebuild(window),
            "A passive notice blocked input or rebuilding");
    busy.hide();
    notice.hide();
    require(!overlays.popupVisible(), "A hidden notice counted as a visible popup");
    prompt = new QWidget(&window);
    prompt->hide();
    require(overlays.blocksRebuild(window), "A hidden book prompt allowed a rebuild");
    auto retained = overlays.teardown();
    retained.destroy();
    require(prompt, "Overlay teardown deleted a book prompt");
    delete prompt.data();

    for (int round = 0; round < 2; ++round) {
        feature.open(window);
        lower = new ModalOverlay(&window);
        lower->setInputBarrier(false);
        lower->show();
        overlays.raisePopups();
        const auto above = [&] {
            return window.children().indexOf(feature.dialog.data())
                    > window.children().indexOf(lower.data());
        };
        require(above() && overlays.inVisiblePopup(feature.child.data()) && overlays.inputBarrier()
                        && overlays.blocksRebuild(window),
                "Opening the lower popup last changed feature order or input handling");
        lower->raise();
        overlays.raisePopups(lower.data());
        require(!above(), "Restacking undid an explicit popup raise");
        overlays.raisePopups();
        require(above(), "The feature dialog did not return to its declared position");

        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(feature.dialog.data(), &escape);
        require(!feature.dialog->isVisible() && !overlays.inputBarrier()
                        && !overlays.inVisiblePopup(feature.child.data()),
                "A dismissed feature dialog still intercepted input");
        lower->hide();
        require(!overlays.blocksRebuild(window), "Dismissed dialogs blocked a rebuild");
        auto parent = feature.dialog;
        auto child = feature.child;
        auto teardown = overlays.teardown();
        feature.detach();
        teardown.hideAndDisconnect(&window);
        teardown.destroy();
        require(!parent && !child && !lower, "A dialog or child survived its teardown snapshot");
    }
}

int main(int argc, char **argv)
{
    {
        const QString emoji = QString::fromUtf8("📚");
        const QString ellipsis = QString::fromUtf8("…");
        for (const int limit : { 36, 40 }) {
            const int maximum = limit == 36 ? 36 : 80;
            const QString prefix(limit - 1, 'a');
            const QString tail(81, 'b');
            require(kobalt::elideBookmarkExcerpt(prefix + emoji + tail, limit, maximum)
                            == prefix + ellipsis,
                    "Truncating a bookmark or annotation excerpt split a surrogate pair");
            const QString complete = prefix.mid(1) + emoji;
            require(kobalt::elideBookmarkExcerpt(complete + tail, limit, maximum)
                            == complete + ellipsis,
                    "An excerpt dropped a complete supplementary character");
            require(kobalt::elideBookmarkExcerpt(emoji, limit, maximum) == emoji,
                    "A short excerpt lost its supplementary character");
        }
    }

#ifdef Q_OS_LINUX
    // Noto Sans Math may be installed system-wide. This fixture must begin
    // without it in Qt, then prove the private face is registered on demand.
    // The configuration has no font folders. It keeps fontconfig's rule that
    // names sans-serif as the default family: without a default family, Qt's
    // fixed system font has no family, and rich text with <pre> crashes.
    QTemporaryDir fontEnvironment;
    require(fontEnvironment.isValid(), "Cannot isolate the component font environment");
    const auto fontConfig = fontEnvironment.filePath("fonts.conf");
    QFile config(fontConfig);
    require(config.open(QIODevice::WriteOnly), "Cannot create the component font configuration");
    require(config.write(
                    "<fontconfig><match target=\"pattern\">"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>sans-serif</string></test>"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>serif</string></test>"
                    "<test qual=\"all\" name=\"family\" compare=\"not_eq\"><string>monospace</string></test>"
                    "<edit name=\"family\" mode=\"append_last\"><string>sans-serif</string></edit>"
                    "</match></fontconfig>\n")
                    > 0,
            "Cannot write the component font configuration");
    config.close();
    qputenv("FONTCONFIG_FILE", fontConfig.toUtf8());
#endif
    QApplication app(argc, argv);
    QTemporaryDir diagnosticDirectory;
    require(diagnosticDirectory.isValid(), "Cannot create font diagnostic directory");
    kobalt::initializeDiagnostics(diagnosticDirectory.path());
    // Linux runs this process without system fonts. Give Qt a known face
    // before the opening view initializes the private renderer.
    const auto qtFont = QFontDatabase::addApplicationFontFromData(
            kobalt::test::readerAssets().manifestFontData("IBMPlexSans-Regular.ttf"));
    require(qtFont >= 0, "Cannot register the Qt search excerpt font");
    checkSearchExcerptFit(false);
    QFontDatabase::removeApplicationFont(qtFont);
    {
        // The loading view is built before the whole bundle is verified. A
        // font used before then must not stop the faces registering later.
        const auto early = kobalt::ui::interfaceFont();
        Q_UNUSED(early);
        kobalt::AssetBundle opening(kobalt::test::readerAssets().root(),
                                    QStringLiteral(KOBALT_VERSION));
        require(kobalt::ui::initializeOpeningFonts(opening),
                "Cannot load the opening view's fonts");
        require(QFontInfo(kobalt::ui::interfaceFont()).family() == "IBM Plex Sans"
                        && QFontInfo(kobalt::ui::brandFont(32)).family() == "Instrument Serif",
                "Opening view does not draw in the interface fonts");
    }
    require(kobalt::test::readerAssets().available(),
            "Component assets failed manifest verification");
    bool facesChanged = true;
    require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets(), &facesChanged),
            "Cannot load verified UI font bytes");
    require(!facesChanged,
            "Full font initialization replaced the opening faces and repaints the loading view");
    require(QFontInfo(kobalt::ui::interfaceFont()).family() == "IBM Plex Sans"
                    && QFontInfo(kobalt::ui::chromeFont()).family() == "IBM Plex Mono"
                    && QFontInfo(kobalt::ui::brandFont(32)).family() == "Instrument Serif",
            "Component font substitution");
    checkPreparedOpeningFonts();
    require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets()),
            "Cannot restore the component fonts");
    dismissedContent();
    overlayStack();
    featureOverlays();
    checkSearchExcerptFit(true);
    checkWrappedLineTint();
    checkHalfSpacedFits();
    checkCheckBox();
    checkPrivateTextDrawing();
    {
        int loads = 0;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString() == "font-native-fallback-load")
                ++loads;
        });
        QLineEdit editor;
        editor.setFont(kobalt::ui::interfaceFont(24));
        kobalt::ui::prepareNativeEditor(&editor);
        editor.setText("Latin text");
        editor.resize(400, 80);
        QPixmap image(editor.size());
        editor.render(&image);
        require(loads == 0, "Latin editor loaded script fallback fonts");
        editor.setText(QString::fromUtf8("مرحبا"));
        editor.render(&image);
        require(loads == 1, "Arabic editor did not load exactly its needed fallback");
        editor.render(&image);
        require(loads == 1, "Unchanged editor registered its fallback again");
        require(kobalt::ui::initializeInterfaceFonts(kobalt::test::readerAssets()),
                "Cannot reset editor fonts");
        editor.render(&image);
        require(loads == 2, "Existing editor lost its fallback after asset reinitialization");
        kobalt::setDiagnosticObserver({});
    }
    checkPrivateInterfaceText(kobalt::test::readerAssets());
    {
        // A line break is not a missing glyph. Labels measure their whole
        // text, line breaks included, so a notice with a paragraph break
        // must not open the bundled fallbacks on the GUI thread.
        using namespace kobalt::ui;
        const auto &assets = kobalt::test::readerAssets();
        int loads = 0;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString() == "font-load-start")
                ++loads;
        });
        require(initializePrivateInterfaceText(assets), "Cannot reset private interface text");
        measurePrivateText(QStringLiteral("Latin"), interfaceFont(24));
        loads = 0;
        measurePrivateText(QStringLiteral("first\nsecond\r\n\nthird\tfourth"), interfaceFont(24));
        require(loads == 0, "Line breaks loaded fallback fonts");
        // A fallback loads only when its character map has the character. The
        // Japanese full stop has the Common script, so no script picks the CJK
        // collection for it; the search must skip every file without it.
        QVector<double> sizes;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString() == "font-load-start") {
                ++loads;
                sizes.append(event.value("file_bytes").toDouble());
            }
        });
        const auto loadsFor = [&](const QString &text) {
            require(initializePrivateInterfaceText(assets), "Cannot reset private interface text");
            measurePrivateText(QStringLiteral("Latin"), interfaceFont(24));
            loads = 0;
            sizes.clear();
            measurePrivateText(text, interfaceFont(24));
            return loads;
        };
        const double collection = QFileInfo(assets.file("fonts/NotoSerifCJK-Regular.ttc")).size();
        require(loadsFor(QString(QChar(0x3002))) == 1 && sizes.value(0) == collection,
                "A Japanese full stop loaded fonts that lack it");
        require(loadsFor(QString::fromUcs4(U"\U00010400")) == 0,
                "A character no bundled font maps loaded fallback fonts");
        // Noto Serif Italic lacks U+20C0, which Noto Serif Regular maps. Italic
        // text must not load the italic file for it.
        const auto loadsInFont = [&](const QString &text, const QFont &font) {
            require(initializePrivateInterfaceText(assets), "Cannot reset private interface text");
            measurePrivateText(QStringLiteral("Latin"), font);
            loads = 0;
            sizes.clear();
            measurePrivateText(text, font);
            return loads;
        };
        auto italic = interfaceFont(24);
        italic.setItalic(true);
        const double regularSerif = QFileInfo(assets.file("fonts/NotoSerif-Regular.ttf")).size();
        require(loadsInFont(QString(QChar(0x20C0)), italic) == 1 && sizes.value(0) == regularSerif,
                "Italic text loaded a style file that lacks the character");
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString() == "font-load-start")
                ++loads;
        });
        // A control character takes no space and draws nothing, also in a font
        // that lacks it: Instrument Serif has no carriage return.
        {
            const auto brand = brandFont(32);
            require(measurePrivateText(QStringLiteral("a\r"), brand)
                                    == measurePrivateText(QStringLiteral("a"), brand)
                            && measurePrivateText(QStringLiteral("a\n"), interfaceFont(24))
                                    == measurePrivateText(QStringLiteral("a"), interfaceFont(24)),
                    "A control character took space");
            require(!renderPrivateText(QStringLiteral("a\rb"), brand).missingGlyphs,
                    "A carriage return drew a missing glyph");
        }
        const auto notice = [&](bool savedLocally) {
            require(initializePrivateInterfaceText(assets), "Cannot reset private interface text");
            loads = 0;
            QWidget parent;
            parent.resize(1072, 1448);
            kobalt::SaveErrorView view(&parent, {}, false, kobalt::SaveErrorView::Cause::TimedOut,
                                       savedLocally);
            view.setGeometry(parent.rect());
            parent.grab();
            return loads;
        };
        // The close-now text adds a paragraph break to the same notice.
        require(notice(true) == notice(false),
                "The save timeout notice with a paragraph break loaded fallback fonts");
        kobalt::setDiagnosticObserver({});
    }
    {
        using namespace kobalt::ui;
        const auto &assets = kobalt::test::readerAssets();
        const QStringList files{ assets.file("fonts/IBMPlexSans-Regular.ttf") };
        renderPrivateText(QStringLiteral("Font Preview"), chromeFont(32));
        const auto retained = privateInterfaceFontBytes();
        const FontPreviewScale scale{ 30, 34, 8, 192, 5 };
        const auto regular = renderFontPreviewBitmap(files, "IBM Plex Sans", "Font Preview",
                                                     QSize(400, 100), scale, 0, false, true, false);
        const auto heavy = renderFontPreviewBitmap(files, "IBM Plex Sans", "Font Preview",
                                                   QSize(400, 100), scale, 10, false, true, false);
        require(!regular.isNull() && regular.format() == QImage::Format_Indexed8
                        && regular != heavy,
                "Bitmap preview lost the selected font or weight");
        require(privateInterfaceFontBytes() == retained,
                "Isolated preview populated the GUI font cache");
        require(renderFontPreviewBitmap(files, "IBM Plex Sans", "Too large", QSize(4096, 4096),
                                        scale, 0, false, true, false)
                        .isNull(),
                "Preview accepted an unbounded bitmap");
        // A script font names itself in Latin letters it lacks. The preview
        // must use the bundled fallback, as the interface renderer does,
        // and must not cache an empty bitmap.
        const QStringList arabic{ assets.file("fonts/NotoNaskhArabic-Regular.ttf") };
        const auto inked = [](const QImage &image) {
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.scanLine(y)[x] >= 128)
                        return true;
            return false;
        };
        const auto fallbacks = privateInterfaceFontFiles();
        require(fallbacks.contains("NotoSerif-Regular.ttf"),
                "Preview workers lost the bundled fallback files");
        const auto named =
                renderFontPreviewBitmap(arabic, "Noto Naskh Arabic", "Noto Naskh Arabic",
                                        QSize(400, 100), scale, 0, false, true, false, fallbacks);
        require(!named.isNull() && inked(named),
                "Script font preview drew its Latin name without a fallback");
        require(renderFontPreviewBitmap(arabic, "Noto Naskh Arabic", "Noto Naskh Arabic",
                                        QSize(400, 100), scale, 0, false, true, false)
                        .isNull(),
                "Preview without fallbacks hid missing glyphs");
        require(privateInterfaceFontBytes() == retained,
                "Preview fallbacks populated the GUI font cache");
        // Labels render their samples while painting, so a page shows every
        // sample in its first paint. Count renders through the diagnostics.
        int renders = 0;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString() == "font-preview-bitmap")
                ++renders;
        });
        SampleLabel label;
        label.optical = true;
        label.resize(500, 160);
        label.setFont(chromeFont(32));
        label.setText("Font Preview");
        const auto plain = label.grab().toImage();
        label.setPreviewSource(fontPreviewSource("IBM Plex Sans", files));
        const auto first = label.grab().toImage();
        require(renders == 1 && first != plain, "Font sample did not render in its first paint");
        require(fontPreviewCacheBytes() >= label.width() * label.height() + 1024,
                "Bitmap cache accounting omitted the coverage palette");
        require(label.grab().toImage() == first && renders == 1, "A cached sample rendered again");
        label.setAppearance({ 8, "off" });
        require(label.grab().toImage() != first && renders == 2, "Weight reused a stale bitmap");
        // More distinct labels than fit in the cache must evict old masks.
        for (int i = 0; i < 70; ++i) {
            label.setText(QString("Preview %1").arg(i));
            label.grab();
            require(fontPreviewCacheBytes() <= fontPreviewBitmapBudget,
                    "Bitmap cache exceeded its budget");
        }
        require(privateInterfaceFontBytes() == retained, "Browsing bitmaps retained font files");
        // A font that cannot render keeps the ordinary label and does not
        // reopen its files on every paint.
        label.setText("Font Preview");
        label.setAppearance({});
        label.setPreviewSource(fontPreviewSource("Broken", { assets.file("fonts/missing.ttf") }));
        const int before = renders;
        const auto broken = label.grab().toImage();
        label.grab();
        require(renders == before + 1, "A failed sample rendered on every paint");
        label.setPreviewSource({});
        require(broken == label.grab().toImage(),
                "A failed sample did not keep the ordinary label");
        kobalt::setDiagnosticObserver({});
    }

    {
        using namespace kobalt::ui;
        const int savedWeight = interfaceWeight();
        const int savedDensity = density();
        for (int ppi : { 212, 300 }) {
            setDensity(ppi);
            for (bool dark : { false, true })
                for (const auto &font :
                     { interfaceFont(px(40)), chromeFont(px(40)), brandFont(px(40)) }) {
                    const auto render = [&](int weight, bool sample, int sampleWeight = 0) {
                        setInterfaceWeight(weight);
                        QImage image(px(600), px(100), QImage::Format_RGB32);
                        image.fill(dark ? Qt::black : Qt::white);
                        QPainter painter(&image);
                        painter.setFont(font);
                        painter.setPen(dark ? Qt::white : Qt::black);
                        if (sample)
                            drawOpticalText(painter, image.rect(), "Exit Kobalt", false,
                                            { sampleWeight, QStringLiteral("off") });
                        else
                            drawOpticalText(painter, image.rect(), "Exit Kobalt");
                        painter.end();
                        return image;
                    };
                    const auto regular = render(0, false);
                    const auto heavier = render(heavierTextSteps, false);
                    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
                    if (!output.isEmpty()) {
                        require(QDir().mkpath(output),
                                "Cannot create interface text capture directory");
                        require(heavier.save(output
                                             + QString("/text-%1-%2-%3.png")
                                                       .arg(font.family())
                                                       .arg(ppi)
                                                       .arg(dark ? "dark" : "light")),
                                "Cannot save interface text capture");
                    }
                    require(regular != heavier,
                            "Optical UI labels ignored the default interface weight");
                    require(heavier == render(heavierTextSteps, true, heavierTextSteps),
                            "Optical UI labels used a different weight from interface labels");
                    for (int weight : { 0, 4 })
                        require(render(0, true, weight) == render(heavierTextSteps, true, weight),
                                "Font samples inherited the interface weight instead of their explicit weight");
                }
        }
        setDensity(savedDensity);
        setInterfaceWeight(savedWeight);
    }
    {
        using namespace kobalt::ui;
        QWidget host;
        styleRoot(&host);
        Button button("Theme", &host);
        LightSwipeNotice notice(&host);
        auto *caption = notice.findChild<QLabel *>("lightSwipeCaption");
        require(caption, "Swipe notice has no caption");
        // Replay the same widgets in both directions. Platform gray roles must
        // not leak into either looks or custom painting after a theme change.
        for (bool dark : { false, true, false, true }) {
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            const auto theme = themeColors(dark);
            QPalette base;
            for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
                for (const auto role :
                     { QPalette::Light, QPalette::Dark, QPalette::Mid, QPalette::Midlight })
                    base.setColor(group, role, Qt::magenta);
            const auto colors = readerPalette(base, dark);
            applyReaderPalette(&host, colors);
            setLook(&button, Look().inked(Tone::Ink).filled(Tone::Paper));
            applyReaderPalette(&button, colors);
            for (const auto &entry : { qMakePair(QPalette::Window, theme.paper),
                                       qMakePair(QPalette::WindowText, theme.ink),
                                       qMakePair(QPalette::Highlight, theme.ink),
                                       qMakePair(QPalette::HighlightedText, theme.paper),
                                       qMakePair(QPalette::Mid, theme.disabledInk),
                                       qMakePair(QPalette::Midlight, theme.pressedPaper),
                                       qMakePair(QPalette::Light, theme.divider),
                                       qMakePair(QPalette::Dark, theme.outline) })
                for (const auto group :
                     { QPalette::Active, QPalette::Inactive, QPalette::Disabled }) {
                    // A disabled button's text takes the disabled label ink.
                    const bool disabledText =
                            group == QPalette::Disabled && entry.first == QPalette::WindowText;
                    require(button.palette().color(group, entry.first)
                                    == (disabledText ? theme.disabledLabel : entry.second),
                            "Styled widget retained a platform color instead of the fixed theme");
                }
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
            require(button.palette().color(QPalette::PlaceholderText) == theme.secondaryInk,
                    "Placeholder text retained the platform color");
#endif
            QLabel sample(&host);
            for (const auto &entry :
                 { qMakePair(Tone::Ink, theme.ink), qMakePair(Tone::Paper, theme.paper),
                   qMakePair(Tone::Disabled, theme.disabledInk),
                   qMakePair(Tone::DisabledLabel, theme.disabledLabel),
                   qMakePair(Tone::Pressed, theme.pressedPaper),
                   qMakePair(Tone::Divider, theme.divider), qMakePair(Tone::Outline, theme.outline),
                   qMakePair(Tone::Note, theme.secondaryInk),
                   // Captions and notes use plain ink in light.
                   qMakePair(Tone::Caption, dark ? theme.secondaryInk : theme.ink) })
                require(toneColor(&sample, entry.first) == entry.second,
                        "Look tones and theme colors disagree");
            applyReaderPalette(caption, colors);
            require(caption->palette().color(QPalette::WindowText) == theme.swipeCaptionInk,
                    "Theme replay left the swipe caption in its previous theme");
            require(theme.swipeCaptionInk == QColor(dark ? "#aaaaaa" : "#666666")
                            && theme.lightHintPaper == QColor(dark ? "#222222" : "#e6e6e6")
                            && theme.sleepPaper == QColor(dark ? "#202020" : "#ffffff")
                            && theme.overviewPaper == QColor(dark ? "#242424" : "#f1f1f1")
                            && theme.openingTrack == QColor(dark ? "#2c2c2c" : "#d3d3d3")
                            && theme.modalFade.alpha() == 90
                            && theme.modalPattern
                                    == QColor(dark ? 170 : 85, dark ? 170 : 85, dark ? 170 : 85,
                                              150)
                            && theme.sleepDim == QColor(0, 0, 0, 40),
                    "Theme flattened an intentional surface or caption color");
        }
        QLabel rule(&host);
        for (bool dark : { false, true }) {
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.setProperty("kobalt_palette", QStringLiteral("sepia"));
            const ThemeColors theme = themeColors(dark, "sepia");
            for (bool softer : { false, true, false }) {
                host.setProperty(softerDividersProperty, softer);
                const auto line = dividerColor(&rule);
                const int contrast = qAbs(qGray(line.rgb()) - qGray(theme.paper.rgb()));
                const int standard = qAbs(qGray(theme.divider.rgb()) - qGray(theme.paper.rgb()));
                require(softer ? contrast > 0 && contrast < standard : line == theme.divider,
                        "Divider contrast did not follow the preference");
                const auto colors = readerPalette({}, dark, "sepia", softer);
                require(colors.color(QPalette::Light) == line
                                && colors.color(QPalette::WindowText) == theme.ink
                                && colors.color(QPalette::Dark) == theme.outline,
                        "A softer divider changed a color outside the separator role");
                require(toneColor(&rule, Tone::Divider) == line,
                        "The divider tone did not follow the preference");
            }
        }
        host.setProperty("kobalt_palette", QVariant());
        // A look names the interface face, so a restyle follows a new one.
        QLabel sample(&host);
        require(ownLook(&sample) == Look(), "An unset widget look has no overrides");
        const auto sampleLook = Look().typeface(Face::Interface);
        setLook(&sample, sampleLook);
        require(ownLook(&sample) == sampleLook, "The widget lost its explicit look");
        for (const auto &family : { QString(), QStringLiteral("Kobalt Test Face"), QString() }) {
            setInterfaceFontFamily(family);
            restyle(&sample);
            require(sample.font().family() == interfaceFont().family(),
                    "A restyled look kept the previous interface font");
        }
    }
    {
        QWidget host;
        host.resize(1264, 1680);
        kobalt::ui::LightSwipeNotice notice(&host);
        notice.centerIn(host.size());
        notice.show();
        require(notice.testAttribute(Qt::WA_TransparentForMouseEvents),
                "Light indicator intercepts swipe input");
        auto *value = notice.findChild<QLabel *>("lightSwipeValue");
        auto *caption = notice.findChild<QLabel *>("lightSwipeCaption");
        for (bool warm : { false, true })
            for (int percent : { 0, 30, 50, 80, 100 }) {
                notice.setLevel(warm, percent);
                require(value->text() == QString::number(percent) + '%',
                        "Light indicator percentage differs from the service");
                require(caption->text()
                                == kobalt::strings::get(warm ? "light_panel.warmth"
                                                             : "light_panel.brightness")
                                           .toUpper(),
                        "Light indicator names the wrong control");
                require(notice.rect().contains(value->geometry())
                                && notice.rect().contains(caption->geometry()),
                        "Light indicator labels exceed the card");
                const auto image = notice.grab().toImage();
                const int middleX = image.width() / 2, middleY = image.height() / 2;
                const auto ink = notice.palette().color(QPalette::WindowText);
                for (int offset = 0; offset < int(kobalt::ui::metrics::chrome::heavyRule); ++offset)
                    require(image.pixel(offset, middleY) == ink.rgba()
                                    && image.pixel(image.width() - 1 - offset, middleY)
                                            == ink.rgba()
                                    && image.pixel(middleX, offset) == ink.rgba()
                                    && image.pixel(middleX, image.height() - 1 - offset)
                                            == ink.rgba(),
                            "Light indicator is missing its heavy border on an edge");
            }
        notice.setLevel(false, -1);
        require(value->text() == "0%", "Light indicator does not clamp low values");
        notice.setLevel(true, 120);
        require(value->text() == "100%", "Light indicator does not clamp high values");
        notice.centerIn(QSize(1680, 1264));
        require(notice.geometry().center() == QRect(0, 0, 1680, 1264).center(),
                "Light indicator is off center in landscape");
    }
    {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::styleRoot(&host);
        kobalt::ui::PagerBar pager(&host, "test");
        for (int count : { 0, 1 }) {
            pager.setPage(0, count, {}, true);
            require(!pager.previous->isEnabled() && !pager.next->isEnabled(),
                    "Empty or single-page list enabled a turn");
            require(pager.turnTarget(-1) == 0 && pager.turnTarget(1) == 0,
                    "Empty or single-page list changed page");
        }
        pager.setPage(0, 3, {}, true);
        require(pager.previous->isEnabled() && pager.turnTarget(-1) == 2,
                "List previous did not wrap");
        pager.setPage(2, 3, {}, true);
        require(pager.next->isEnabled() && pager.turnTarget(1) == 0, "List next did not wrap");
        pager.setPage(2, 3);
        require(!pager.next->isEnabled() && pager.turnTarget(1) == 2,
                "Bounded content pager wrapped");
        auto *hint = host.findChild<QLabel *>("testContinuationHint");
        require(hint, "Paged list has no continuation hint");
        pager.setPage(0, 3);
        pager.setBlankArea({ 0, 500, 600, 100 });
        hint->ensurePolished();
        require(!hint->isHidden() && hint->font().italic(),
                "Paged list lost its italic continuation hint");
        require(hint->geometry() == QRect(0, 500, 600, 100),
                "Continuation hint escaped the blank area");
        require(hint->testAttribute(Qt::WA_TransparentForMouseEvents),
                "Continuation hint intercepts list taps");
        pager.setBlankArea({ 0, 500, 600, 1 });
        require(hint->isHidden(), "Continuation hint appeared in a short gap");
        pager.setBlankArea({ 0, 500, 1, 100 });
        require(hint->isHidden(), "Continuation hint appeared in a narrow gap");
        pager.setPage(2, 3, {}, true);
        pager.setBlankArea({ 0, 500, 600, 100 });
        require(hint->isHidden(), "Last list page promised more content");
        pager.setPage(0, 1);
        pager.setBlankArea({ 0, 500, 600, 100 });
        require(hint->isHidden(), "Single-page list promised more content");
        pager.setPage(0, 3);
        require(hint->isHidden(), "New list content reused a stale blank area");
    }
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 212, 300 })
            for (bool dark : { false, true }) {
                setDensity(ppi);
                QWidget first, second;
                styleRoot(&first);
                styleRoot(&second);
                const auto setTheme = [](QWidget &host, bool dark) {
                    kobalt::ui::WidgetTheme::setDark(&host, dark);
                    auto colors = host.palette();
                    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                    host.setPalette(colors);
                };
                setTheme(first, dark);
                setTheme(second, !dark);
                {
                    QWidget controls;
                    setTheme(controls, dark);
                    applyReaderPalette(&controls, readerPalette(controls.palette(), dark));
                    controls.resize(px(700), px(180));
                    controls.show();
                    {
                        DropdownButton profile(&controls);
                        profile.resize(px(600), px(90));
                        profile.setText("Kobalt");
                        profile.setForward(true);
                        setTreeLook(&profile, looks::font(metrics::text::secondary));
                        applyReaderPalette(&profile, controls.palette());
                        profile.show();
                        app.processEvents();
                        const auto image = profile.grab().toImage();
                        const auto area = image.rect().adjusted(px(8), px(8), -px(100), -px(8));
                        QRect ink;
                        for (int y = area.top(); y <= area.bottom(); ++y)
                            for (int x = area.left(); x <= area.right(); ++x)
                                if (dark ? qGray(image.pixel(x, y)) > 192
                                         : qGray(image.pixel(x, y)) < 64)
                                    ink |= QRect(x, y, 1, 1);
                        require(!ink.isEmpty()
                                        && qAbs(ink.left() - int(metrics::choices::fontButtonLeft))
                                                <= px(4),
                                "Forward profile label is not left-aligned");
                        require(qAbs(ink.center().y() - image.rect().center().y()) <= 1,
                                "Forward profile label is not vertically centered");
                    }
                    QVBoxLayout rows(&controls);
                    SegmentedRow segments(&controls, &rows, "contrastSegments", "Header");
                    auto *small = segments.add("contrastSmall", "Small");
                    auto *large = segments.add("contrastLarge", "Large");
                    app.processEvents();
                    for (const bool enabled : { true, false })
                        for (const bool checked : { false, true })
                            for (const bool pressed : { false, true }) {
                                small->setEnabled(enabled);
                                (checked ? small : large)->setChecked(true);
                                small->setDown(pressed);
                                applyReaderPalette(small, readerPalette(controls.palette(), dark));
                                const auto image = small->grab().toImage();
                                const auto color = !enabled
                                        ? themeColors(dark).disabledLabel
                                        : controls.palette().color(checked || pressed
                                                                           ? QPalette::Window
                                                                           : QPalette::WindowText);
                                const auto area =
                                        image.rect().adjusted(px(8), px(8), -px(8), -px(8));
                                int pixels = 0;
                                for (int y = area.top(); y <= area.bottom(); ++y)
                                    for (int x = area.left(); x <= area.right(); ++x)
                                        pixels += image.pixelColor(x, y) == color;
                                require(pixels > 10,
                                        "Segment label disappeared after palette propagation");
                            }
                }
                PaintCountingListRow row(&first);
                row.setCheckable(true);
                row.resize(px(480), metrics::list::twoLines);
                row.setTitle("A long title with words to elide across the row");
                row.setDetail("A detail");
                row.setAccessory(ListRow::Caption{ "123456789", px(60) });
                first.resize(row.size());
                first.show();
                row.show();
                app.processEvents();
                row.clearFocus();
                row.setAttribute(Qt::WA_UnderMouse, false);
                const auto normalRow = row.grab().toImage();
                row.setAttribute(Qt::WA_UnderMouse, true);
                require(row.grab().toImage() == normalRow, "List rows change appearance on hover");
                row.setDown(true);
                require(row.grab().toImage() != normalRow, "List rows lack press feedback");
                row.setDown(false);
                require(row.grab().toImage() == normalRow,
                        "List rows stay highlighted after release");
                int clicks = 0;
                QObject::connect(&row, &QPushButton::clicked, &first, [&] { ++clicks; });
                StyleCountingObserver observer;
                for (auto *label : { row.titleLabel(), row.detailLabel(), row.captionLabel(),
                                     row.leadingLabel(), row.trailingLabel() })
                    label->installEventFilter(&observer);
                const auto labelInk = [&](QLabel *label, QColor color) {
                    require(label->palette().color(QPalette::WindowText) == color,
                            "List label styles lag behind presentation state");
                };
                labelInk(row.titleLabel(), first.palette().color(QPalette::WindowText));
                row.blockSignals(true);
                row.setChecked(true);
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                row.setChecked(false);
                row.blockSignals(false);
                labelInk(row.titleLabel(), first.palette().color(QPalette::WindowText));
                row.blockSignals(true);
                const QPoint point = row.rect().center();
                QMouseEvent press(QEvent::MouseButtonPress, QPointF(point), row.mapToGlobal(point),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, QPointF(point),
                                    row.mapToGlobal(point), Qt::LeftButton, Qt::NoButton,
                                    Qt::NoModifier);
                QApplication::sendEvent(&row, &press);
                QApplication::sendEvent(&row, &release);
                require(row.isChecked(), "Signal-blocked row input lost its native checked state");
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                row.setChecked(false);
                row.blockSignals(false);
                row.setChecked(true);
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                // Applying the window theme to existing children must keep
                // the selected row's contrasting text, including in Qt5.
                for (auto *label : { row.titleLabel(), row.detailLabel(), row.captionLabel(),
                                     row.leadingLabel(), row.trailingLabel() })
                    applyReaderPalette(label, first.palette());
                require(row.titleLabel()->palette().color(QPalette::WindowText)
                                == first.palette().color(QPalette::Window),
                        "Applying the theme erased the selected row label color");
                row.setEnabled(false);
                labelInk(row.titleLabel(), themeColors(&row).disabledLabel);
                row.setEnabled(true);
                row.setChecked(false);
                // In light, secondary lines use plain ink, as the title does.
                labelInk(row.detailLabel(),
                         dark ? noteColor(&row) : first.palette().color(QPalette::WindowText));
                row.setTitlePixels(px(34));
                require(row.titleLabel()->font().pixelSize() == px(34),
                        "Owned title pixels do not reach the row label");
                app.processEvents();
                observer.changes = 0;
                row.paints = 0;
                const auto geometry = row.titleLabel()->geometry();
                row.setAccessory(ListRow::Caption{ "123456789", px(60) });
                row.setTitlePixels(px(34));
                row.setTitle(row.text());
                row.setDetail("A detail");
                row.setCaption("");
                row.setLeading("");
                app.processEvents();
                require(row.paints == 0 && observer.changes == 0
                                && row.titleLabel()->geometry() == geometry,
                        "Unchanged row accessory or title pixels repeats presentation work");
                const int previousWidth = row.titleLabel()->width();
                auto trailingFont = row.trailingLabel()->font();
                trailingFont.setLetterSpacing(QFont::AbsoluteSpacing, px(10));
                row.trailingLabel()->setFont(trailingFont);
                require(row.titleLabel()->width() < previousWidth,
                        "Child font change leaves stale trailing reservation");
                row.setAccessory(ListRow::Chevron{});
                require(row.accessoryValue().kind() == ListRow::Accessory::Kind::Chevron
                                && !row.accessoryValue().caption()
                                && row.trailingLabel()->isHidden()
                                && row.trailingLabel()->text().isEmpty(),
                        "Chevron retains a stale trailing caption");
                row.setAccessory(ListRow::Caption{ "", -1 });
                require(row.accessoryValue().caption()->reservedWidth == 0,
                        "Caption reservation does not clamp negative widths");
                row.setAccessory(ListRow::None{});
                require(row.accessoryValue().kind() == ListRow::Accessory::Kind::None
                                && !row.accessoryValue().caption()
                                && row.titleLabel()->width() > previousWidth,
                        "Empty accessory keeps trailing space reserved");
                // Rows draw with their parent's colors, even if their own palette is explicit.
                row.setPalette(first.palette());
                auto changed = first.palette();
                changed.setColor(QPalette::WindowText, QColor("#123456"));
                first.setPalette(changed);
                labelInk(row.titleLabel(), QColor("#123456"));
                row.setParent(&second);
                labelInk(row.titleLabel(), second.palette().color(QPalette::WindowText));
                labelInk(row.detailLabel(),
                         darkTheme(&row) ? noteColor(&row)
                                         : second.palette().color(QPalette::WindowText));
                changed.setColor(QPalette::WindowText, QColor("#654321"));
                first.setPalette(changed);
                labelInk(row.titleLabel(), second.palette().color(QPalette::WindowText));
                second.resize(row.size());
                second.show();
                row.show();
                app.processEvents();
                observer.changes = 0;
                const auto look = ownLook(row.titleLabel());
                row.grab();
                row.grab();
                require(observer.changes == 0 && ownLook(row.titleLabel()) == look,
                        "List painting mutates label styles");
                require(clicks == 0, "Row presentation updates emit user intent");
                auto *removed = new ListRow(&first);
                removed->setCheckable(true);
                removed->resize(px(240), px(100));
                removed->show();
                QPointer<ListRow> alive(removed);
                QObject::connect(removed, &QPushButton::clicked, &first,
                                 [removed] { delete removed; });
                const QPoint target = removed->rect().center();
                QMouseEvent down(QEvent::MouseButtonPress, QPointF(target),
                                 removed->mapToGlobal(target), Qt::LeftButton, Qt::LeftButton,
                                 Qt::NoModifier);
                QMouseEvent up(QEvent::MouseButtonRelease, QPointF(target),
                               removed->mapToGlobal(target), Qt::LeftButton, Qt::NoButton,
                               Qt::NoModifier);
                QApplication::sendEvent(removed, &down);
                QApplication::sendEvent(removed, &up);
                require(!alive, "List row cannot be deleted during its click callback");
            }
        setDensity(savedDensity);
    }
    for (bool dark : { false, true }) {
        namespace metrics = kobalt::ui::metrics;
        QWidget host;
        host.resize(640, 600);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        auto palette = host.palette();
        palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(palette);
        kobalt::ui::styleRoot(&host);
        host.show();
        kobalt::ui::ModalOverlay loading(&host);
        loading.card()->message("Applying appearance changes", "updatingText");
        loading.fitCard();
        for (qint64 elapsed : { qint64(0), qint64(999), qint64(1000) }) {
            loading.setDelayedProgress(true, elapsed, 37, "Applying appearance changes...");
            auto *bar = dynamic_cast<kobalt::ui::ProgressBar *>(
                    loading.findChild<QWidget *>("applyingProgress"));
            require(bar && bar->value() == 37, "Loading bar does not use reported progress");
            require(loading.isVisible() == (elapsed >= 1000),
                    "Appearance notice appears before one second or fails to appear afterwards");
            require(!bar->isHidden() == (elapsed >= 1000),
                    "Appearance bar does not follow the one-second threshold");
            require(loading.card()->findChildren<QLabel *>().size() == 1
                            && loading.findChild<QLabel *>("updatingText")->text()
                                    == "Applying appearance changes...",
                    "Relayout notice must contain only its reason label");
            if (elapsed >= 1000)
                require(loading.card()->rect().contains(bar->geometry()),
                        "Loading bar exceeds the modal card");
        }
        for (const auto &message : { "Enabling Bold Reading...", "Disabling Bold Reading...",
                                     "Updating page layout..." }) {
            loading.setDelayedProgress(true, 1100, 0, message);
            require(loading.findChild<QLabel *>("updatingText")->text() == message
                            && loading.card()->findChildren<QLabel *>().size() == 1
                            && dynamic_cast<kobalt::ui::ProgressBar *>(
                                       loading.findChild<QWidget *>("applyingProgress"))
                                            ->value()
                                    == 0,
                    "Replacing a relayout reason adds a second label or retains old progress");
        }
        loading.setDelayedProgress(false, 2500, 100);
        require(!loading.isVisible()
                        && dynamic_cast<kobalt::ui::ProgressBar *>(
                                   loading.findChild<QWidget *>("applyingProgress"))
                                   ->isHidden(),
                "Completed loading notice remains visible");
        loading.setDelayedProgress(true, 0, 0);
        require(!loading.isVisible()
                        && dynamic_cast<kobalt::ui::ProgressBar *>(
                                   loading.findChild<QWidget *>("applyingProgress"))
                                   ->isHidden(),
                "A new render inherits the previous loading notice");
        kobalt::ui::ListRow row(&host);
        row.setTitle("A very long chapter name that must fit in a narrow row");
        require(row.sizeHint().height() == metrics::list::oneLine,
                "One-line row has a different height");
        row.setDetail("A passage from the book");
        require(row.sizeHint().height() == metrics::list::twoLines,
                "Two-line row has a different height");
        row.setCaption("12 MAY 2026");
        require(row.sizeHint().height() == metrics::list::threeLines,
                "Three-line row has a different height");
        auto *remove = row.addAction("remove", "Remove bookmark");
        row.setLeading("01");
        row.setAccessory(kobalt::ui::ListRow::Caption{ "123", 60 });
        row.resize(480, row.sizeHint().height());
        row.show();
        QApplication::processEvents();
        require(row.titleLabel()->text() != row.text()
                        && row.titleLabel()->text().contains(QChar(0x2026)),
                "Row title is not elided");
        require(remove->width() == metrics::chrome::cellWidth && remove->height() == row.height()
                        && remove->geometry().right() == row.width() - 1,
                "Trailing action does not fill its cell");
        require(row.titleLabel()->geometry().right() < row.trailingLabel()->x()
                        && row.trailingLabel()->geometry().right() < remove->x(),
                "Row text overlaps its trailing cell");
        row.setCheckable(true);
        row.setChecked(true);
        QApplication::processEvents();
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 255 : 0),
                "Current row is not inverted");
        row.setDown(true);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 255 : 0),
                "Pressed current row loses its inversion");
        row.setDown(false);
        row.setChecked(false);
        row.setDown(true);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 51 : 221),
                "Pressed row has a different highlight");
        row.setDown(false);
        row.setEnabled(false);
        require(qGray(row.grab().toImage().pixel(3, 3)) == (dark ? 0 : 255),
                "Disabled row highlights");
        kobalt::ui::ListHeader header(&host);
        header.resize(480, metrics::list::headerHeight);
        header.setCaptions("Contents · 16 chapters", "Page");
        require(header.leftLabel()->text() == QStringLiteral("Contents · 16 chapters")
                        && header.rightLabel()->text() == "Page"
                        && header.leftLabel()->font().capitalization() == QFont::AllUppercase
                        && header.leftLabel()->geometry().right() < header.rightLabel()->x(),
                "List header loses captions or overlaps columns");
    }
    {
        QWidget reader;
        reader.show();
        kobalt::BrowserHandoff handoff;
        bool suspended = false;
        handoff.begin(&reader, [&] { return !suspended; });
        QWidget wireless;
        wireless.setObjectName("N3Dialog");
        wireless.show();
        QApplication::processEvents();
        require(reader.isVisible(), "Unrelated native dialog hid the reader");
        wireless.hide();
        QApplication::processEvents();
        QWidget dialog;
        dialog.setObjectName("N3Dialog");
        QWidget browser(&dialog);
        browser.setObjectName("N3BrowserView");
        dialog.show();
        browser.show();
        QApplication::processEvents();
        require(reader.isHidden(), "Native browser did not hide the modal reader");
        require(kobalt::BrowserHandoff::activeFor(&reader),
                "Browser handoff did not block the visibility check from waking the reader");
        dialog.hide();
        QApplication::processEvents();
        require(reader.isVisible(), "Closing the native browser did not restore the reader");
        require(!kobalt::BrowserHandoff::activeFor(&reader),
                "Closed browser kept the reader wake blocked");
        handoff.begin(&reader, [&] { return !suspended; });
        dialog.show();
        browser.show();
        QApplication::processEvents();
        suspended = true;
        dialog.hide();
        QApplication::processEvents();
        require(reader.isHidden() && kobalt::BrowserHandoff::activeFor(&reader),
                "Sleeping the browser released its reader handoff");
        suspended = false;
        dialog.show();
        QApplication::processEvents();
        require(reader.isHidden(), "Waking the browser restored the reader above it");
        dialog.hide();
        QApplication::processEvents();
        require(reader.isVisible() && !kobalt::BrowserHandoff::activeFor(&reader),
                "Closing the resumed browser did not restore the reader");
        auto *removed = new QWidget;
        removed->setObjectName("N3Dialog");
        auto *removedBrowser = new QWidget(removed);
        removedBrowser->setObjectName("N3BrowserView");
        handoff.begin(&reader, [&] { return !suspended; });
        removed->show();
        QApplication::processEvents();
        suspended = true;
        delete removed;
        QApplication::processEvents();
        require(reader.isHidden() && !kobalt::BrowserHandoff::activeFor(&reader),
                "Destroyed browser left a suspended reader held indefinitely");
    }
    {
        // A reader in a page of Nickel's view stack hides with its page, before
        // the browser shows. It must already count as covered on that hide, or
        // it drops its dictionary lookup.
        struct PageReader final : QWidget
        {
            using QWidget::QWidget;
            bool coveredOnHide = false;
            int changes = 0;

            bool event(QEvent *event) override
            {
                if (event->type() == QEvent::DynamicPropertyChange)
                    ++changes;
                return QWidget::event(event);
            }

            void hideEvent(QHideEvent *event) override
            {
                coveredOnHide = kobalt::BrowserHandoff::activeFor(this);
                QWidget::hideEvent(event);
            }
        };

        QWidget page;
        auto *reader = new PageReader(&page);
        require(!kobalt::BrowserHandoff::activeFor(reader), "A new page has no browser");
        const int before = reader->changes;
        kobalt::platform::NativeBrowser::setActive(reader, false);
        kobalt::platform::NativeBrowser::setActive(reader, false);
        require(reader->changes == before + 1,
                "The first explicit false must notify the reader once");
        page.show();
        QApplication::processEvents();
        kobalt::BrowserHandoff handoff;
        handoff.begin(reader, [] { return true; });
        page.hide();
        QApplication::processEvents();
        require(reader->coveredOnHide,
                "A reader page hidden for the browser did not count as covered while hiding");
        require(!kobalt::BrowserHandoff::activeFor(&page),
                "A browser over an embedded reader marked its host window");
        QWidget dialog;
        dialog.setObjectName("N3Dialog");
        QWidget browser(&dialog);
        browser.setObjectName("N3BrowserView");
        dialog.show();
        QApplication::processEvents();
        dialog.hide();
        page.show();
        QApplication::processEvents();
        require(!kobalt::BrowserHandoff::activeFor(reader),
                "Closing the browser kept the reader page covered");
        handoff.begin(reader, [] { return true; });
        page.hide();
        page.show();
        QApplication::processEvents();
        require(!kobalt::BrowserHandoff::activeFor(reader),
                "A reader page shown again before any browser stayed covered");
    }
    const int openingDensity = kobalt::ui::density();

    struct OpeningScreen
    {
        int width, height, ppi;
    };

    // Reader widgets use physical pixels, including the desktop canvas.
    for (const auto &screen : { OpeningScreen{ 420, 500, 150 }, OpeningScreen{ 840, 1000, 300 },
                                OpeningScreen{ 800, 600, 212 }, OpeningScreen{ 1072, 1448, 300 } })
        for (bool dark : { false, true }) {
            kobalt::ui::setDensity(screen.ppi);
            QJsonObject preferences;
            preferences["dark_mode"] = dark;
            QWidget background;
            background.resize(screen.width, screen.height);
            background.show();
            auto view = kobalt::createOpening(&background, preferences,
                                              kobalt::test::makeHostPresentation);
            auto *window = view->window();
            window->resize(screen.width, screen.height);
            window->show();
            app.processEvents();
            auto *progress = window->findChild<QProgressBar *>("openingProgress");
            auto *label = window->findChild<QLabel *>("openingLabel");
            auto *hint = window->findChild<QLabel *>("openingHint");
            require(progress && progress->isVisible() && label, "normal opening has progress");
            require(!window->findChild<QWidget *>("openingFailure"),
                    "normal opening builds no failure card");
            view->showFallback(kobalt::OpeningFallback::Protected);
            app.processEvents();
            require(progress->isVisible() && progress->value() == 100
                            && !window->findChild<QWidget *>("openingFailure"),
                    "handoff keeps a completed progress bar without confirmation");
            require(label->text() == kobalt::strings::get("opening.native"), "handoff caption");
            view->showFallback(kobalt::OpeningFallback::Remembered);
            app.processEvents();
            require(hint->text() == kobalt::strings::get("opening.remembered").toUpper()
                            && !window->findChild<QWidget *>("openingFailure"),
                    "remembered failure uses neutral automatic handoff");
            view->showFallback(kobalt::OpeningFallback::Failure);
            app.processEvents();
            auto *failure = window->findChild<QWidget *>("openingFailure");
            auto *retry = window->findChild<QPushButton *>("openingNative");
            auto *back = window->findChild<QPushButton *>("openingBack");
            require(failure && retry && back, "failure builds its card");
            auto *failureTitle = failure->findChild<QLabel *>("modalTitle");
            auto *failureBody = failure->findChild<QLabel *>("modalDescription");
            require(retry->isVisible() && back->isVisible() && failureBody->isVisible(),
                    "failure has two actions and explanation");
            require(failureTitle->text() == kobalt::strings::get("opening.failed"),
                    "failure caption");
            require(failureTitle->font().pixelSize() == int(kobalt::ui::metrics::notice::titleText),
                    "failure uses the modal title size");
            for (auto *widget :
                 { static_cast<QWidget *>(failureTitle), static_cast<QWidget *>(failureBody),
                   static_cast<QWidget *>(retry), static_cast<QWidget *>(back) })
                require(QFontInfo(widget->font()).family() == kobalt::ui::interfaceFontFamily(),
                        "failure uses the shared interface font");
            require(failureTitle->geometry().bottom() < failureBody->geometry().top()
                            && failureBody->geometry().bottom() < retry->geometry().top(),
                    "failure content does not overlap");
            require(failure->rect().contains(
                            failure->findChild<QWidget *>("modalCard")->geometry()),
                    "failure card fits");
            int accepted = 0, rejected = 0;
            QObject::connect(window, &QDialog::accepted, [&] {
                ++accepted;
                require(!window->isVisible(), "native continuation must not have a modal splash");
            });
            QObject::connect(window, &QDialog::rejected, [&] { ++rejected; });
            retry->click();
            require(accepted == 1 && rejected == 0, "native action accepts");
            window->show();
            back->click();
            require(rejected == 1, "back action rejects");
        }
    kobalt::ui::setDensity(openingDensity);

    {
        using namespace kobalt::ui;
        QWidget host;
        host.setFont(interfaceFont());
        styleRoot(&host);
        BackButton back("Exit Kobalt", &host);
        back.setObjectName("readingMenuReturn");
        back.setContentsMargins(0, 0, metrics::panel::exitLabelExtraRight, 0);
        // A late font change must not retain the width measured at construction.
        for (int pixels : { 40, 52 }) {
            setLook(&back, looks::brand(pixels));
            back.ensurePolished();
            back.resize(back.sizeHint().width(), 112);
            host.resize(600, 200);
            host.show();
            app.processEvents();
            const int available = back.width() - metrics::navigation::labelLeft
                    - metrics::navigation::labelRight - back.contentsMargins().right();
            require(back.fontMetrics().elidedText(back.text(), Qt::ElideRight, available)
                            == back.text(),
                    "Back button size hint truncates the Exit Kobalt caption");
        }
        if (app.arguments().contains("--exit-button-only"))
            return 0;
    }
    {
        using namespace kobalt;
        strings::showKeys(true);
        QWidget host;
        ChapterGraph graph(&host);
        require(graph.findChild<QLabel *>("graphChapterCaption")->text() == "stats.chapter",
                "Chapter caption does not expose its catalog key");
        graph.setProgress("Title", 4, 10, 12, 25, 100);
        // Nickel's count: chapter page 4 of 10 is 40%.
        require(graph.findChild<QLabel *>("graphChapterPercent")->text() == "common.percent [40]",
                "Key mode lost the formatting argument");
        strings::showKeys(false);
    }
    {
        using namespace kobalt::ui;
        BatteryIndicator battery(nullptr);
        auto batteryColors = battery.palette();
        batteryColors.setColor(QPalette::Window, Qt::white);
        batteryColors.setColor(QPalette::WindowText, Qt::black);
        battery.setPalette(batteryColors);
        battery.setAutoFillBackground(true);
        battery.show();
        int previous = -1;
        for (int percent : { 0, 10, 25, 50, 75, 90, 100 }) {
            battery.setStatus(percent, false);
            app.processEvents();
            const auto image = battery.grab().toImage();
            int ink = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = image.width() - metrics::panel::batteryIconSize; x < image.width();
                     ++x)
                    ink += qGray(image.pixel(x, y)) < 128;
            require(ink > previous, "Battery fill does not track small percentage changes");
            previous = ink;
        }
    }
    {
        using namespace kobalt::ui;
        // Interface text is unhinted on every path, including style sheet
        // fonts that resolve against an interface font.
        for (const auto &font : { interfaceFont(24), chromeFont(24), captionFont(), brandFont(24) })
            require(font.hintingPreference() == QFont::PreferNoHinting,
                    "Interface font asks for hinting");
        // Nickel's style sheet makes check boxes italic, and a text link is
        // underlined. Painting resolves a font against its widget's, so the
        // interface fonts set these themselves and stay upright and plain.
        QFont decorated;
        decorated.setItalic(true);
        decorated.setUnderline(true);
        for (const auto &font : { interfaceFont(24), chromeFont(24), captionFont() }) {
            const auto painted = font.resolve(decorated);
            require(!painted.italic() && !painted.underline(),
                    "Interface font took a widget's italic or underline");
        }
        QWidget parent;
        parent.setFont(interfaceFont());
        QLabel styled(&parent);
        styled.setStyleSheet("font-size:20px;font-weight:600;");
        styled.ensurePolished();
        require(styled.font().hintingPreference() == QFont::PreferNoHinting,
                "Style sheet font lost the interface hinting preference");
        // Qt 5.2 polishes style sheet fonts with the default hinting. The
        // window's keeper turns such a font back to unhinted.
        QWidget window;
        keepInterfaceUnhinted(&window);
        QLabel reset(&window);
        QFont polished = interfaceFont(20);
        polished.setHintingPreference(QFont::PreferDefaultHinting);
        reset.setFont(polished);
        require(reset.font().hintingPreference() == QFont::PreferNoHinting,
                "Window kept a font with the default hinting");
        QWidget elsewhere;
        QLabel outside(&elsewhere);
        outside.setFont(polished);
        require(outside.font().hintingPreference() == QFont::PreferDefaultHinting,
                "Hinting keeper changed a widget in another window");
    }
    {
        using namespace kobalt::ui;
        QVector<int> icons;
        for (int id = int(ControlIcon::Search); id <= int(ControlIcon::More); ++id)
            icons.append(id);
        for (const auto icon :
             { ControlIcon::SearchChapter, ControlIcon::SearchBefore, ControlIcon::SearchAfter,
               ControlIcon::SearchOptions, ControlIcon::DeviceRotate })
            icons.append(int(icon));
        for (const int id : icons) {
            const auto black = controlIcon(ControlIcon(id))
                                       .pixmap(64, 64)
                                       .toImage()
                                       .convertToFormat(QImage::Format_ARGB32);
            const auto white = controlIcon(ControlIcon(id), Qt::white)
                                       .pixmap(64, 64)
                                       .toImage()
                                       .convertToFormat(QImage::Format_ARGB32);
            require(!black.isNull() && black.size() == white.size(),
                    "Bundled icon resource is missing");
            int ink = 0;
            for (int y = 0; y < black.height(); ++y)
                for (int x = 0; x < black.width(); ++x) {
                    const auto b = QColor::fromRgba(black.pixel(x, y)),
                               w = QColor::fromRgba(white.pixel(x, y));
                    require(b.alpha() == w.alpha(), "Icon tint changed its shape");
                    if (b.alpha() > 128) {
                        ++ink;
                        require(b.lightness() == 0 && w.lightness() == 255,
                                "Icon tint lost theme contrast");
                    }
                }
            require(ink > 20, "Bundled icon is empty");
        }
    }
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            CheckCellButton button(ControlIcon::DeviceRotate, nullptr);
            button.resize(button.sizeHint());
            button.show();
            QApplication::processEvents();
            const auto unchecked = button.grab().toImage();
            int toggles = 0;
            QObject::connect(&button, &QPushButton::toggled, &button, [&] { ++toggles; });
            button.click();
            require(button.isCheckable() && button.isChecked() && toggles == 1,
                    "Checkbox header button must toggle once per click");
            const auto checked = button.grab().toImage();
            require(checked != unchecked, "Checkbox header button did not show its checked state");
            const QRect top(0, 0, unchecked.width(), unchecked.height() / 2);
            require(checked.copy(top) == unchecked.copy(top),
                    "Checking a header button moved or inverted its icon");
            button.setEnabled(false);
            button.click();
            require(button.isChecked() && toggles == 1,
                    "Disabled checkbox header button changed its saved choice");
        }
        setDensity(savedDensity);
    }
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            for (int id = int(ControlIcon::Search); id <= int(ControlIcon::Download); ++id) {
                const auto glyph = ControlIcon(id);
                const auto icon = controlIcon(glyph);
                for (int size : { 19, 37, 83, 256 }) {
                    const auto raster = icon.pixmap(size, size).toImage();
                    require(raster.size() == QSize(size, size),
                            "Vector icon did not render at its requested pixel size");
                    int visible = 0;
                    for (int y = 0; y < size; ++y)
                        for (int x = 0; x < size; ++x)
                            visible += qAlpha(raster.pixel(x, y)) > 32;
                    require(visible > 3, "Vector glyph has no visible ink");
                    QImage direct(size, size, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    {
                        QPainter painter(&direct);
                        icon.paint(&painter, direct.rect());
                    }
                    require(direct.convertToFormat(QImage::Format_ARGB32)
                                    == raster.convertToFormat(QImage::Format_ARGB32),
                            "Icon pixmap and direct drawing use different geometry");
                }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                for (qreal dpr : { 1., 1.5, 2. }) {
                    const int pixels = qRound(38 * dpr);
                    const auto raster = icon.pixmap(QSize(38, 38), dpr);
                    require(raster.size() == QSize(pixels, pixels)
                                    && qFuzzyCompare(raster.devicePixelRatio(), dpr),
                            "Vector icon applied device pixel ratio twice or lost its physical resolution");
                    QImage direct(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    direct.setDevicePixelRatio(dpr);
                    {
                        QPainter painter(&direct);
                        icon.paint(&painter, QRect(0, 0, 38, 38));
                    }
                    require(direct.convertToFormat(QImage::Format_ARGB32)
                                    == raster.toImage().convertToFormat(QImage::Format_ARGB32),
                            "High-DPI icon bitmap differs from direct vector drawing");
                }
#endif
            }
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, false);
            Button action(&host);
            for (auto glyph : { ControlIcon::Close, ControlIcon::Search, ControlIcon::Portrait,
                                ControlIcon::Download }) {
                action.setIconConfiguration({ glyph, IconRendition::Action });
                for (auto state : { QIcon::Off, QIcon::On }) {
                    const auto image = action.icon()
                                               .pixmap(QSize(128, 128), QIcon::Normal, state)
                                               .toImage()
                                               .convertToFormat(QImage::Format_ARGB32);
                    int ink = 0;
                    QRect bounds;
                    for (int y = 0; y < image.height(); ++y)
                        for (int x = 0; x < image.width(); ++x) {
                            const auto color = QColor::fromRgba(image.pixel(x, y));
                            if (color.alpha() > 128) {
                                require(color.lightness() == (state == QIcon::Off ? 0 : 255),
                                        "Action icon lost its active color");
                                bounds = bounds.united(QRect(x, y, 1, 1));
                                ++ink;
                            }
                        }
                    require(ink > 20, "Action rendition has no visible ink");
                    int extent = qRound(128.
                                        * int(glyph == ControlIcon::Close
                                                      ? metrics::control::closeInkSize
                                                      : metrics::control::actionInkSize)
                                        / int(metrics::control::iconCanvas));
                    if (glyph == ControlIcon::Search || glyph == ControlIcon::Download) {
                        // Regular Phosphor icons keep a shared scale rather than
                        // stretching each silhouette to the same visible extent.
                        const auto original = controlIcon(glyph).pixmap(256, 256).toImage();
                        QRect originalBounds;
                        for (int y = 0; y < original.height(); ++y)
                            for (int x = 0; x < original.width(); ++x)
                                if (qAlpha(original.pixel(x, y)) > 128)
                                    originalBounds = originalBounds.united(QRect(x, y, 1, 1));
                        extent = qRound(128. * int(metrics::control::actionInkSize)
                                        / int(metrics::control::iconCanvas)
                                        * qMax(originalBounds.width(), originalBounds.height())
                                        / 224.);
                    }
                    require(qAbs(qMax(bounds.width(), bounds.height()) - extent) <= 2,
                            "Action icon does not fit its configured vector scale");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                    const auto highDpi =
                            action.icon().pixmap(QSize(38, 38), 2., QIcon::Normal, state);
                    QImage direct(76, 76, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    direct.setDevicePixelRatio(2.);
                    {
                        QPainter painter(&direct);
                        action.icon().paint(&painter, QRect(0, 0, 38, 38), Qt::AlignCenter,
                                            QIcon::Normal, state);
                    }
                    require(highDpi.size() == QSize(76, 76) && highDpi.devicePixelRatio() == 2.
                                    && direct.convertToFormat(QImage::Format_ARGB32)
                                            == highDpi.toImage().convertToFormat(
                                                    QImage::Format_ARGB32),
                            "Action or active icon loses final device resolution");
#endif
                }
            }
        }
        setDensity(savedDensity);
        const auto cachedIcon = controlIcon(ControlIcon::Search, QColor("#153759"));
        const auto first = cachedIcon.pixmap(64, 64);
        const auto repeated = cachedIcon.pixmap(64, 64);
        require(first.cacheKey() == repeated.cacheKey(),
                "Repeated icon requests did not reuse their final-size raster");
        const auto recreated = controlIcon(ControlIcon::Search, QColor("#153759")).pixmap(64, 64);
        require(first.cacheKey() == recreated.cacheKey(),
                "Short-lived icons did not share their final-size raster");
        for (int color = 0; color < 80; ++color)
            controlIcon(ControlIcon::Search, QColor(color, 100, 200)).pixmap(64, 64);
        const auto evicted = cachedIcon.pixmap(64, 64);
        require(first.cacheKey() != evicted.cacheKey() && first.toImage() == evicted.toImage(),
                "Bounded icon cache failed to evict or changed regenerated pixels");
        const auto oversized = cachedIcon.pixmap(400, 400);
        const auto oversizedAgain = cachedIcon.pixmap(400, 400);
        require(oversized.cacheKey() != oversizedAgain.cacheKey()
                        && oversized.toImage() == oversizedAgain.toImage(),
                "Oversized icon entered the bounded cache or changed uncached output");
        const auto disabled = cachedIcon.pixmap(QSize(64, 64), QIcon::Disabled);
        require(disabled.toImage() != evicted.toImage(),
                "Icon cache mixed disabled and normal pixels");
        for (const QColor &ink : { QColor(Qt::black), QColor(Qt::white), QColor("#666666") }) {
            for (int transform = 0; transform < 5; ++transform) {
                QImage expected(120, 120, QImage::Format_ARGB32_Premultiplied);
                expected.fill(QColor("#4675a3"));
                QImage actual = expected;
                const auto prepare = [transform](QPainter &painter) {
                    if (transform == 1)
                        painter.translate(.25, .5);
                    if (transform == 2)
                        painter.scale(1.5, .75);
                    if (transform == 3) {
                        painter.translate(110, 0);
                        painter.scale(-1, 1);
                    }
                    if (transform == 4)
                        painter.setOpacity(.8);
                };
                {
                    QPainter painter(&expected);
                    prepare(painter);
                    paintOpeningIcon(painter, ControlIcon::Lock, QRect(10, 10, 64, 64), ink);
                }
                {
                    QPainter painter(&actual);
                    prepare(painter);
                    controlIcon(ControlIcon::Lock, ink).paint(&painter, QRect(10, 10, 64, 64));
                }
                require(actual == expected,
                        "Cached or transformed icon changed direct vector edge composition");
            }
        }
        QImage paper(96, 96, QImage::Format_ARGB32_Premultiplied);
        paper.fill(QColor("#4675a3"));
        QPainter painter(&paper);
        painter.setOpacity(.8);
        painter.setPen(Qt::red);
        painter.setBrush(Qt::green);
        painter.translate(2, 3);
        painter.setClipRect(QRect(0, 0, 90, 90));
        const auto transform = painter.transform();
        const auto pen = painter.pen();
        const auto brush = painter.brush();
        const auto clip = painter.clipRegion();
        for (int turn = 0; turn < 4; ++turn)
            controlIcon(ControlIcon(int(ControlIcon::Portrait) + turn), Qt::black, true)
                    .paint(&painter, QRect(5, 5, 76, 76));
        require(painter.transform() == transform && painter.pen() == pen && painter.brush() == brush
                        && painter.clipRegion() == clip && qFuzzyCompare(painter.opacity(), .8)
                        && painter.compositionMode() == QPainter::CompositionMode_SourceOver,
                "Drawing an icon changed its caller's painter state");
        painter.end();
        for (int y = 0; y < paper.height(); ++y)
            for (int x = 0; x < paper.width(); ++x)
                require(qAlpha(paper.pixel(x, y)) == 255,
                        "Orientation icon erased its caller's background");
    }
    {
        using namespace kobalt::ui;
        // The thick bezel must match the physical edge after Qt's rotation.
        for (bool sideButtons : { false, true }) {
            for (int turn = 0; turn < 4; ++turn) {
                const auto image = controlIcon(ControlIcon(int(ControlIcon::Portrait) + turn),
                                               Qt::black, sideButtons)
                                           .pixmap(128, 128)
                                           .toImage();
                int ink[4]{}; // top, right, bottom, left
                for (int along = 45; along < 83; ++along)
                    for (int edge = 0; edge < 40; ++edge) {
                        ink[0] += qAlpha(image.pixel(along, edge));
                        ink[1] += qAlpha(image.pixel(127 - edge, along));
                        ink[2] += qAlpha(image.pixel(along, 127 - edge));
                        ink[3] += qAlpha(image.pixel(edge, along));
                    }
                const int expected = ((sideButtons ? 1 : 2) - turn + 4) % 4;
                for (int edge = 0; edge < 4; ++edge)
                    require(edge == expected || ink[expected] > ink[edge],
                            "Rotation icon shows the wrong physical bezel edge");
            }
        }
    }
    {
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        kobalt::LinkPanel note(&host);
        kobalt::LinkDetails details;
        details.kind = kobalt::LinkKind::Footnote;
        details.target = "passage";
        details.chapter = "Notes:";
        details.html = "<p>Short note.</p>";
        const QRect readingArea(0, 80, 1072, 1288);
        QString destination;
        note.navigate = [&](const QString &target) { destination = target; };
        note.open(details, QRect(80, 100, 150, 40), readingArea);
        QApplication::processEvents();
        auto *text = dynamic_cast<kobalt::ui::PagedText *>(note.findChild<QWidget *>("linkText"));
        auto *open = note.findChild<QPushButton *>("linkOpen");
        auto *next = note.findChild<QPushButton *>("linkNext");
        require(readingArea.contains(note.geometry()), "Lower note overlaps the reading footer");
        require(note.y() > 500 && text->pages() == 1 && !next->isEnabled(),
                "Short note geometry or paging is incorrect");
        require(destination.isEmpty(), "Opening a note navigated without choosing Show in book");
        auto *row = static_cast<kobalt::ui::CaptionButton *>(open);
        require(row->text() == kobalt::strings::get("link_panel.show_in_book")
                        && row->caption()
                                == kobalt::strings::get("link_panel.in_chapter").arg("Notes"),
                "Show in book does not name the note's chapter");
        require(open->height() == kobalt::ui::metrics::links::returnHeight,
                "Show in book is not a return-row height");
        {
            // The row closes a lower sheet with a divider where it meets the footer strip.
            QImage image(note.size(), QImage::Format_ARGB32);
            note.render(&image);
            const QColor edge =
                    QColor::fromRgba(image.pixel(note.width() / 2, open->geometry().bottom()));
            require(edge == kobalt::ui::dividerColor(&note),
                    "Show in book lacks its bottom divider");
        }
        open->click();
        require(destination == details.target, "Show in book lost its destination");
        details.html =
                QString("<p>A long paragraph with enough text to wrap into several lines at the reader UI size.</p>")
                        .repeated(80);
        note.open(details, QRect(80, 1100, 150, 40), readingArea);
        QApplication::processEvents();
        require(readingArea.contains(note.geometry()), "Upper note overlaps the reading header");
        require(note.y() < 120 && text->pages() > 1 && next->isEnabled(),
                "Long note did not paginate above its reference");
        next->click();
        require(text->page() == 1, "Note Next did not advance");
        note.findChild<QPushButton *>("linkPrevious")->click();
        require(text->page() == 0, "Note Previous did not return");
        details.target.clear();
        details.chapter.clear();
        details.html = "<p>A hidden note.</p>";
        note.open(details, {});
        QApplication::processEvents();
        require(!open->isVisible() && text->page() == 0 && text->pages() == 1,
                "Hidden note retained a target or old pagination");
        host.resize(1480, 720);
        details.target = "passage";
        details.html = "<p>First line.<br/>Second line.</p>";
        note.open(details, QRect(80, 100, 100, 40), host.rect());
        QApplication::processEvents();
        require(text->pages() == 1 && open->isVisible(),
                "A short footnote must fit beside its controls on a landscape phone");
        QWidget browserHost;
        browserHost.resize(1264, 1680);
        browserHost.show();
        kobalt::WebsiteDialog website(&browserHost);
        const QString address = "https://example.org/";
        website.open(address);
        QApplication::processEvents();
        auto *confirm = website.findChild<QPushButton *>("linkOpen");
        require(confirm && !confirm->isEnabled(),
                "Unavailable browser did not disable confirmation");
        auto *decline = website.findChild<QPushButton *>("linkNo");
        require(decline && decline->isVisible(), "External website has no No action");
        int browserCalls = 0, dismissals = 0;
        website.browserAvailable = [] { return true; };
        website.openBrowser = [&](const QUrl &url) {
            ++browserCalls;
            return url == QUrl(address);
        };
        website.dismissed = [&] { ++dismissals; };
        website.open(address);
        QApplication::processEvents();
        require(confirm->isEnabled() && browserCalls == 0, "Browser opened before confirmation");
        decline->click();
        require(browserCalls == 0 && dismissals == 1, "No opened the browser");
        confirm->click();
        require(browserCalls == 1 && dismissals == 2, "Yes did not open and dismiss the link");
        const auto savedScale = kobalt::ui::textScale();
        kobalt::ui::setLargeText(1.5);
        {
            kobalt::WebsiteDialog large(&browserHost);
            large.browserAvailable = [] { return true; };
            large.secondaryButton()->setText("Keep reading without opening the browser");
            large.open(address);
            QApplication::processEvents();
            auto *card = large.card();
            auto *cancel = large.secondaryButton();
            auto *heading = card->findChild<QLabel *>("browserPrompt");
            auto *url = card->findChild<QLabel *>("browserUrl");
            require(url->mapTo(card, QPoint()).y() - heading->mapTo(card, QPoint()).y()
                                    - heading->height()
                            == int(kobalt::ui::metrics::notice::headingGap),
                    "Scrollable browser content changed the shared heading gap");
            require(large.primaryButton()->y() < cancel->y(),
                    "Large-text browser prompt did not stack its actions");
            require(cancel->geometry().bottom() == card->height() - 3,
                    "Scrollable browser content displaced the modal footer");
            const auto pixels = card->grab().toImage();
            const auto ink = card->palette().color(QPalette::WindowText);
            require(pixels.pixelColor(0, cancel->geometry().center().y()) == ink
                            && pixels.pixelColor(pixels.width() / 2, pixels.height() - 1) == ink,
                    "Large-text browser prompt lost its footer frame");
        }
        kobalt::ui::setLargeText(savedScale);
    }
    {
        using namespace kobalt;
        QStringList marks;
        ReaderPanelEvents events;
        events.chapterFrame = [&](ChapterFrame frame) {
            marks.append(frame == ChapterFrame::Opening            ? "open"
                                 : frame == ChapterFrame::Painting ? "paint"
                                                                   : "hide");
        };
        events.trace = [&](const char *name, int) { marks.append(QString::fromLatin1(name)); };
        events.measureChapterRows = [] { return true; };
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        ChoiceScreen choices(&host, events);
        choices.resize(host.size());
        choices.showChoices("Book", { { "Chapter", "1", "chapter1" } });
        const auto image = choices.grab();
        choices.hide();
        const auto beforeMark = [&](const QString &event, const QString &stage) {
            const int index = marks.indexOf(event);
            return index >= 0 && marks.value(index + 1) == stage;
        };
        require(!image.isNull() && beforeMark("open", "chapters-open")
                        && beforeMark("paint", "chapters-paint")
                        && beforeMark("hide", "chapters-hide"),
                "Chapter frame callbacks must run before their trace markers");
        require(marks.contains("rows-state-us") && marks.contains("rows-show-us"),
                "Chapter row tracing omitted its phase totals");
    }
    for (bool dark : { false, true }) {
        QWidget host;
        host.resize(1072, 1448);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        QPalette palette = host.palette();
        palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(palette);
        host.show();
        kobalt::ui::styleRoot(&host);
        kobalt::ChapterContents choices(&host);
        choices.resize(host.size());
        QVector<kobalt::Choice> chapters;
        for (int i = 0; i < 35; ++i)
            chapters.append({ QString("Chapter %1").arg(i + 1),
                              QString::number(i),
                              QString("chapter%1").arg(i),
                              {},
                              i == 1 ? 2 : 1,
                              i * 10 });
        chapters[2].value.clear();
        choices.showChapters("Book <title>", chapters, "chapter34");
        QApplication::processEvents();
        auto *contents = &choices;
        auto *previous = choices.findChild<QPushButton *>("contentsPrevious");
        require(choices.currentPage() == 2
                        && choices.findChild<QPushButton *>("contentsNext")->isEnabled(),
                "Contents did not open on the current chapter's page");
        auto *current = contents->findChild<QLabel *>("chapter34Title");
        require(current && !current->font().bold(), "Current chapter uses a bold label");
        require(contents->findChild<QLabel *>("chapter34Number")->text() == "35"
                        && contents->findChild<QLabel *>("chapter34Page")->text() == "341",
                "Current chapter lost its number or start page");
        auto *currentButton = contents->findChild<QPushButton *>("chapter34");
        const auto selectedPaper = currentButton->grab().toImage().pixel(4, 4);
        require(qGray(selectedPaper) == (dark ? 255 : 0), "Current chapter is not filled with ink");
        currentButton->setDown(true);
        QApplication::processEvents();
        require(currentButton->grab().toImage().pixel(4, 4) == selectedPaper,
                "Pressing the current chapter washes out its selected background");
        currentButton->setDown(false);
        previous->click();
        previous->click();
        QApplication::processEvents();
        require(choices.currentPage() == 0 && previous->isEnabled(),
                "Contents pager did not change the visible page");
        contents->findChild<QPushButton *>("chapter0Toggle")->click();
        auto *parent = contents->findChild<QLabel *>("chapter0Title");
        auto *nested = contents->findChild<QLabel *>("chapter1Title");
        require(parent && nested
                        && parent->x()
                                == contents->findChild<QLabel *>("chapter0Number")
                                                ->geometry()
                                                .right()
                                        + 1
                        && nested->x() > parent->x(),
                "Contents lost chapter depth or indented the root level");
        require(contents->findChild<QLabel *>("chapter0Number")->text() == "01",
                "Chapter numbers are not zero-padded");
        require(!contents->findChild<QPushButton *>("chapter2")->isEnabled(),
                "Unresolved chapter remained navigable");
        auto *row = contents->findChild<QPushButton *>("chapter1");
        row->setFocus(Qt::MouseFocusReason);
        row->setDown(true);
        QApplication::processEvents();
        const int highlight = dark ? 51 : 221;
        const auto pressed = row->grab().toImage();
        require(qGray(pressed.pixel(4, 4)) == highlight
                        && qGray(pressed.pixel(nested->x() + 2, 3)) == highlight,
                "Pressed chapter row does not show a full gray highlight");
        for (int x = 1; x < pressed.width() - 1; ++x)
            require(qGray(pressed.pixel(x, 1)) == highlight,
                    "Chapter highlight has an inset focus outline");
        row->setDown(false);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Released chapter row retains a focus highlight");
        row->clearFocus();
        row->setAttribute(Qt::WA_UnderMouse, true);
        QMouseEvent enter(QEvent::MouseMove, QPointF(4, 4), row->mapToGlobal(QPoint(4, 4)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(row, &enter);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Chapter row highlights on hover");
        row->setAttribute(Qt::WA_UnderMouse, false);
        QMouseEvent leave(QEvent::MouseMove, QPointF(-1, -1), row->mapToGlobal(QPoint(-1, -1)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(row, &leave);
        require(qGray(row->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Chapter row retained its highlight after leaving");
        auto *disabled = contents->findChild<QPushButton *>("chapter2");
        disabled->setAttribute(Qt::WA_UnderMouse, true);
        QApplication::sendEvent(disabled, &enter);
        require(qGray(disabled->grab().toImage().pixel(4, 4)) == (dark ? 0 : 255),
                "Unavailable chapter shows a hover highlight");

        QString target;
        choices.selected = [&](const QString &value) { target = value; };
        contents->findChild<QPushButton *>("chapter1")->click();
        require(target == "1", "Contents paging selected a stale destination");
        bool closed = false;
        choices.back = [&] { closed = true; };
        auto *close = choices.findChild<QPushButton *>("contentsClose");
        close->click();
        require(closed, "Contents close did not return to the reader");
        require(close->y() == 0 && close->geometry().right() == close->parentWidget()->width() - 1
                        && close->width() == kobalt::ui::metrics::chrome::cellWidth,
                "The Chapters bar lost its close cell on the right");
        auto *next = choices.findChild<QPushButton *>("contentsNext");
        previous->click();
        require(choices.currentPage() == 2, "Previous did not wrap to the final contents page");
        next->click();
        require(choices.currentPage() == 0, "Next did not wrap to the first contents page");
        previous->click();
        require(contents->findChild<QPushButton *>("chapter34")->grab().toImage().pixel(4, 4)
                        == selectedPaper,
                "Wrapping changed the selected chapter highlight");
        choices.resize(1448, 1072);
        QApplication::processEvents();
        const auto count = choices.findChild<QLabel *>("contentsPage")->text().split(" of ");
        require(count.size() == 2 && count[0].toInt() == choices.currentPage() + 1
                        && count[0].toInt() <= count[1].toInt(),
                "Contents resize left the current page outside its range");
        choices.showChapters("Short book", chapters.mid(0, 3), "chapter0");
        require(!next->isVisibleTo(&choices), "A single page of contents shows a pager");
        choices.showChapters("Empty book", {}, {});
        require(contents->findChild<QLabel *>("contentsEmpty")->isVisible(),
                "Empty contents retained stale chapter rows");
        for (auto *button : contents->findChildren<QPushButton *>())
            require(!button->objectName().startsWith("chapter") || !button->isVisible(),
                    "Empty contents retained a navigable chapter");
    }
    // Checks nested visibility, independent heading actions and source identities after filtering.
    for (bool dark : { false, true }) {
        QWidget host;
        host.resize(1072, 1448);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        kobalt::ui::styleRoot(&host);
        host.show();
        kobalt::ChapterContents contents(&host);
        contents.resize(host.size());
        const QVector<kobalt::Choice> chapters{
            { "Part A", "part-a", "a", {}, 2, 0 },
            { "Heading", {}, "heading", {}, 4, -1 },
            { "Duplicate", "same", "current", {}, 8, 12 },
            { "Duplicate", "same", "duplicate", {}, 8, 12 },
            { "Other chapter", "other", "other", {}, 4, 20 },
            { "Part B", "part-b", "b", {}, 2, 30 },
            { "Last chapter", "last", "last", {}, 4, 31 },
        };
        auto button = [&](const QString &name) { return contents.findChild<QPushButton *>(name); };
        auto shown = [&](const QString &name) {
            auto *control = button(name);
            return control && control->isVisibleTo(&contents);
        };
        QString selected;
        contents.selected = [&](const QString &value) { selected = value; };
        contents.showChapters("Nested book", chapters, "current");
        require(shown("current") && shown("duplicate") && !shown("last"),
                "Contents did not expand only the current chapter's ancestors");
        require(button("current")->isChecked() && !button("duplicate")->isChecked(),
                "Duplicate destinations confused the current chapter identity");
        require(button("current")->x() == 0 && button("current")->width() == contents.width(),
                "A leaf chapter does not own its full row hit area");
        require(contents.findChild<QLabel *>("currentNumber")->mapTo(&contents, QPoint()).x()
                        == contents.findChild<QLabel *>("aNumber")->mapTo(&contents, QPoint()).x(),
                "Full-width chapter rows shifted the number column");
        const auto chapterImage = contents.grab().toImage();
        const int activeY = button("current")->geometry().center().y();
        require(chapterImage.pixelColor(0, activeY)
                                == contents.palette().color(QPalette::WindowText)
                        && chapterImage.pixelColor(contents.width() - 1, activeY)
                                == contents.palette().color(QPalette::WindowText),
                "The current leaf chapter does not fill its empty disclosure gutter");
        const int separator = button("duplicate")->geometry().bottom();
        require(chapterImage.pixelColor(0, separator) == kobalt::ui::dividerColor(&contents)
                        && chapterImage.pixelColor(contents.width() - 1, separator)
                                == kobalt::ui::dividerColor(&contents),
                "A leaf chapter's separator does not span the whole panel");
        require(!button("heading")->isEnabled() && button("headingToggle")->isEnabled(),
                "A heading without a destination cannot expand its children");
        require(button("headingToggle")->isChecked()
                        && button("headingToggle")->accessibleName().contains("Heading")
                        && !shown("currentToggle"),
                "Disclosure state, label or leaf visibility is wrong");
        require(button("aToggle")->geometry().right() < button("a")->geometry().left(),
                "Disclosure and title hit areas overlap");
        button("aToggle")->click();
        require(!shown("current") && shown("a") && shown("b") && selected.isEmpty(),
                "Collapsing a group navigated or kept descendants visible");
        button("aToggle")->click();
        require(shown("current") && button("headingToggle")->isChecked(),
                "Reopening a group forgot its nested expansion state");
        button("headingToggle")->click();
        require(!shown("current") && shown("other"),
                "Collapsing an unavailable heading hid a sibling");
        button("bToggle")->click();
        require(shown("last") && contents.findChild<QLabel *>("lastNumber")->text() == "07"
                        && contents.findChild<QLabel *>("lastPage")->text() == "32",
                "Filtering changed source numbering or page captions");
        button("last")->click();
        require(selected == "last", "A recycled row selected its old destination");
        button("a")->click();
        require(selected == "part-a", "A parent title toggled instead of navigating");
        contents.resize(720, 700);
        require(shown("aToggle") && !button("headingToggle")->isChecked(),
                "Resize reset chapter expansion");
        contents.showChapters("Nested book", chapters, {}, kobalt::ChapterGroups::All);
        require(shown("current") && button("aToggle")->isChecked()
                        && button("headingToggle")->isChecked(),
                "All chapters left a current-page group collapsed");
        button("contentsNext")->click();
        require(shown("last") && button("bToggle")->isChecked(),
                "All chapters left a later-page group collapsed");
        contents.showChapters("No collapsing", chapters, "current", kobalt::ChapterGroups::Off);
        require(shown("current") && button("a")->x() == 0 && !shown("aToggle")
                        && !shown("headingToggle"),
                "Off retained disclosure controls or collapsed chapters");
        contents.showChapters("Nested book", chapters, {});
        require(!shown("heading") && !shown("last") && contents.currentPage() == 0,
                "Reopening without a current entry retained expansion state");

        QVector<kobalt::Choice> many;
        for (int i = 0; i < 80; ++i)
            many.append({ QString::number(i),
                          QString::number(i),
                          QString("many%1").arg(i),
                          {},
                          i % 2,
                          i });
        contents.showChapters("Paged groups", many, "many79");
        require(shown("many79"), "The current child did not open on its visible page");
        if (!shown("many78Toggle"))
            button("contentsPrevious")->click();
        require(shown("many78Toggle"), "The preceding page lost the current chapter's parent");
        button("many78Toggle")->click();
        require(shown("many78") && !shown("many79"),
                "Last-page collapse lost its parent or left its child visible");
        contents.resize(1448, 1072);
        const auto caption = contents.findChild<QLabel *>("contentsPage")->text().split(" of ");
        require(caption.size() == 2 && caption[0].toInt() <= caption[1].toInt(),
                "Filtered contents resize left an invalid page");
        contents.showChapters("One group", many.mid(0, 2), {});
        require(!shown("contentsNext"), "Collapsed contents retained an unnecessary pager");
        const int twoRows = kobalt::ui::metrics::chrome::actionHeight
                + kobalt::ui::metrics::contents::stripHeight
                + 2 * kobalt::ui::metrics::list::oneLine;
        contents.resize(720, twoRows);
        auto group = many.mid(0, 4);
        group[2].depth = group[3].depth = 1;
        contents.showChapters("Pager threshold", group, {});
        button("many0Toggle")->click();
        require(shown("contentsNext"), "Expanding did not reserve space for the pager");
        button("contentsNext")->click();
        require(contents.currentPage() == 1, "Expanded contents did not page");
        button("contentsPrevious")->click();
        button("many0Toggle")->click();
        require(!shown("contentsNext") && contents.currentPage() == 0,
                "Collapsing did not reclaim the pager space");
        contents.showChapters("Empty", {}, {});
        for (auto *control : contents.findChildren<QPushButton *>())
            require(!control->isVisibleTo(&contents) || !control->objectName().endsWith("Toggle"),
                    "An empty list retained a disclosure button");
        contents.showChapters("Current group", chapters, "a");
        const auto groupImage = contents.grab().toImage();
        const int groupY = button("a")->geometry().center().y();
        require(groupImage.pixelColor(0, groupY) == contents.palette().color(QPalette::Window)
                        && groupImage.pixelColor(contents.width() - 1, groupY)
                                == contents.palette().color(QPalette::WindowText),
                "The current group's highlight covered its separate disclosure cell");
    }
    std::puts(
            "PASS: chapter groups, row highlights, paging and navigation in light and dark themes");
    {
        namespace chapterMetrics = kobalt::ui::metrics::chapters;
        namespace chrome = kobalt::ui::metrics::chrome;
        using kobalt::strings::get;
        QWidget host;
        host.resize(1072, 1448);
        // Match the font inherited from the production Reader window.
        host.setFont(kobalt::ui::interfaceFont());
        kobalt::ui::styleRoot(&host);
        kobalt::ChapterGraph graph(&host);
        graph.resize(1072, chapterMetrics::graphHeight);
        host.show();
        graph.open();
        QApplication::processEvents();
        auto *message = graph.findChild<QLabel *>("graphMessage");
        auto *bars = graph.findChild<QWidget *>("chapterBars");
        auto *bookCell = graph.findChild<QWidget *>("graphBookCell");
        auto text = [&](const char *name) { return graph.findChild<QLabel *>(name)->text(); };
        graph.setData({}, {}, false, {});
        require(message->isVisible() && message->text() == get("stats.counting")
                        && !bars->isVisible(),
                "Pending counts appeared as an empty graph");
        require(bookCell->isVisible(), "Page figures waited for word counts");
        graph.setData({}, {}, false, "Native count failed");
        require(message->text() == get("chapter_graph.chapter_lengths_are_unavailable")
                        && bookCell->isVisible(),
                "Failed counts remained in the loading state");
        QVector<kobalt::ChapterLink> chapters{ { "Short", "a", 0, 0, 100 },
                                               { "Long", "b", 1, 0, 400 } };
        QPalette colors = host.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        colors.setColor(QPalette::Mid, QColor(128, 128, 128));
        graph.setPalette(colors);
        graph.setData(chapters, {}, true, {});
        QApplication::processEvents();
        const auto image = bars->grab().toImage();
        const int chartHeight = chapterMetrics::barsHeight,
                  barWidth = chapterMetrics::maximumBarWidth;
        const int groupLeft = (image.width() - 2 * barWidth - chapterMetrics::gapWide) / 2;
        require(qGray(image.pixel(groupLeft, chartHeight / 2)) == 255
                        && qGray(image.pixel(image.width() - groupLeft - barWidth, chartHeight / 2))
                                == 0,
                "Graph heights do not distinguish native word counts from equal page lengths");
        require(qGray(image.pixel(groupLeft - 1, chartHeight - 4)) == 255
                        && qGray(image.pixel(groupLeft, chartHeight - 4)) == 0
                        && qGray(image.pixel(image.width() - groupLeft, chartHeight - 4)) == 255,
                "Short-book bars exceed their width cap or are not centered");
        require(!graph.findChild<QPushButton *>("graphNext")->isVisible(),
                "A short graph exposed paging controls");
        // Long chapters retain their ratios even when all exceed three times
        // the median. The maximum on another graph page still sets the scale.
        QVector<kobalt::ChapterLink> even;
        for (int i = 0; i < 21; ++i)
            even.append({ QString::number(i), QString::number(i), i, 0, 1000 });
        even[18].words = 6500;
        even[19].words = 9500;
        even[20].words = 10000;
        graph.setData(even, {}, true, {});
        QApplication::processEvents();
        require(graph.graphPages() == 1, "Twenty-one chapters did not fit on one dense chart");
        auto barHeight = [&](const QImage &image, int x) {
            for (int y = 0; y < chartHeight; ++y)
                if (qGray(image.pixel(x, y)) == 0)
                    return chartHeight - y;
            return 0;
        };
        const auto proportional = bars->grab().toImage();
        const int evenWidth = (proportional.width() - 20 * chapterMetrics::gapWide) / 21,
                  evenLeft = (proportional.width() - 21 * evenWidth - 20 * chapterMetrics::gapWide)
                / 2;
        auto barLeft = [&](int index) {
            return evenLeft + index * (evenWidth + chapterMetrics::gapWide);
        };
        require(barHeight(proportional, barLeft(18)) == int(0.65 * chartHeight)
                        && barHeight(proportional, barLeft(19)) == int(0.95 * chartHeight)
                        && barHeight(proportional, barLeft(20)) == chartHeight,
                "Unequal long chapters lost their proportions");
        graph.setDense(false);
        QApplication::processEvents();
        const auto firstPage = bars->grab().toImage();
        const int sparseWidth = (firstPage.width() - 19 * chapterMetrics::sparseGap) / 20;
        const int sparseLeft =
                (firstPage.width() - 20 * sparseWidth - 19 * chapterMetrics::sparseGap) / 2;
        require(barHeight(firstPage, sparseLeft + 19 * (sparseWidth + chapterMetrics::sparseGap))
                        == int(0.95 * chartHeight),
                "Paging normalized a chapter against only the visible chapters");
        graph.findChild<QPushButton *>("graphNext")->click();
        QApplication::processEvents();
        const auto secondPage = bars->grab().toImage();
        require(barHeight(secondPage, sparseLeft) == chartHeight,
                "The longest chapter lost its height on the final graph page");
        graph.setDense(true);
        even.last().words = 10000000;
        graph.setData(even, {}, true, {});
        QApplication::processEvents();
        const auto extreme = bars->grab().toImage();
        require(barHeight(extreme, barLeft(0)) == int(chapterMetrics::minimumBarHeight)
                        && barHeight(extreme, barLeft(20)) == chartHeight,
                "Short chapters lost their visible minimum or changed the longest chapter");
        require(!graph.findChild<QLabel *>("graphLengthCaption"),
                "A length label occupies the chart padding");
        for (int i = 21; i < 80; ++i)
            even.append({ QString::number(i), QString::number(i), i, 0, 1000 });
        graph.setData(even, {}, true, {});
        require(graph.graphPages() == 1
                        && !graph.findChild<QPushButton *>("graphNext")->isVisible(),
                "Eighty chapters did not fit on one dense chart");
        for (int i = 2; i < 180; ++i)
            chapters.append({ QString::number(i), QString::number(i), i, 0, i });
        graph.setData(chapters, { 120, 121, 2, 8 }, true, {});
        graph.open();
        require(graph.graphPage() == 1 && graph.graphPages() == 2,
                "A long dense graph did not page with narrow bars or open at the current chapter");
        auto *next = graph.findChild<QPushButton *>("graphNext");
        require(next->isVisible(), "A paged graph hides its pager");
        graph.findChild<QPushButton *>("graphPrevious")->click();
        while (next->isEnabled())
            next->click();
        require(graph.graphPage() == graph.graphPages() - 1,
                "Graph paging skipped its final entries");
        graph.resize(1448, chapterMetrics::graphHeight);
        QApplication::processEvents();
        require(graph.graphPage() < graph.graphPages(),
                "Resizing left the graph outside its page range");
        graph.resize(1072, chapterMetrics::graphHeight);
        // The sparse chart pages twenty chapters at a time.
        chapters.resize(21);
        graph.setDense(false);
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.open();
        require(graph.graphPage() == 1 && graph.graphPages() == 2,
                "The 21st chapter did not get its own sparse page");
        require(bars->accessibleName()
                        == get("chapter_graph.chapters_to_of").arg(21).arg(21).arg(21),
                "Final graph page has the wrong accessible chapter range");
        QApplication::processEvents();
        const auto lastPage = bars->grab().toImage();
        int filled = 0;
        for (int x = 0; x < lastPage.width(); ++x)
            if (qGray(lastPage.pixel(x, chartHeight - 2)) < 255)
                ++filled;
        require(filled == sparseWidth, "A single final chapter changed its page's bar width");
        // Inspect actual ink spans, including the dense chart's fallback pages.
        // Every last-page column must start at the same x as on a full page.
        auto spans = [&](const QImage &image) {
            QVector<QPair<int, int>> result;
            int start = -1;
            for (int x = 0; x <= image.width(); ++x) {
                const bool ink = x < image.width()
                        && image.pixelColor(x, chartHeight - 1) == QColor(Qt::black);
                if (ink && start < 0)
                    start = x;
                if (!ink && start >= 0) {
                    result.append(qMakePair(start, x - start));
                    start = -1;
                }
            }
            return result;
        };
        for (int width : { 720, 1072, 1264, 1448 }) {
            graph.resize(width, graph.height());
            for (bool dense : { false, true }) {
                QVector<kobalt::ChapterLink> many;
                for (int i = 0; i < (dense ? 180 : 43); ++i)
                    many.append({ QString::number(i), QString::number(i), i, 0, 1000 });
                graph.setDense(dense);
                graph.setData(many, {}, true, {});
                graph.open();
                QApplication::processEvents();
                const auto full = spans(bars->grab().toImage());
                require(!full.isEmpty(), "The full graph page has no bars");
                while (next->isEnabled())
                    next->click();
                QApplication::processEvents();
                const auto last = spans(bars->grab().toImage());
                require(!last.isEmpty() && last.size() <= full.size(),
                        "The final graph page lost its bars");
                for (int i = 0; i < last.size(); ++i)
                    require(last[i] == full[i],
                            "Graph pages changed their column widths, gaps or left alignment");
                if (dense)
                    require(full.first().second >= int(chapterMetrics::minimumBarWidth),
                            "Dense graph paging lost its minimum column width");
            }
        }
        // Replay the sidebar allocation around a normal reader refresh.
        // The current chapter must survive the temporary full-width layout.
        {
            kobalt::ChapterGraph pinned(&host);
            QVector<kobalt::ChapterLink> many;
            for (int i = 0; i < 385; ++i)
                many.append({ QString::number(i), QString::number(i), i, 0, 1000 });
            pinned.resize(1328, chapterMetrics::graphHeight);
            pinned.setDense(false);
            pinned.setData(many, { 150, 151, 1, 10 }, true, {});
            pinned.open();
            pinned.setDense(true);
            const int currentPage = pinned.graphPage();
            require(currentPage > 0, "Pinned graph fixture did not reach a later compact page");
            pinned.resize(1480, pinned.height());
            pinned.resize(1328, pinned.height());
            require(pinned.graphPage() == currentPage,
                    "A sidebar resize hid the current chapter after a graph mode change");
        }
        graph.resize(1072, graph.height());
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setDense(false);
        graph.open();
        graph.findChild<QPushButton *>("graphPrevious")->click();
        int toggles = 0;
        graph.denseChanged = [&](bool) { ++toggles; };
        auto *mode = graph.findChild<QPushButton *>("graphMode");
        require(mode && !mode->isCheckable() && !mode->isChecked()
                        && mode->accessibleName() == get("chapter_graph.show_more_chapters"),
                "The graph mode control has the wrong state or action name");
        mode->click();
        require(!mode->isChecked() && graph.graphPages() == 1
                        && mode->accessibleName() == get("chapter_graph.show_wider_bars"),
                "The graph mode control did not show more chapters");
        mode->click();
        require(!mode->isChecked() && graph.graphPage() == 1 && toggles == 2,
                "Toggling did not return to the current reading chapter");
        graph.setDense(true);
        require(graph.graphPages() == 1, "The dense chart kept the sparse pages");
        const QString longTitle =
                "A chapter with a very long name that needs more than one line of the Stats panel to display completely";
        graph.setProgress(longTitle, 4, 10, 12, 25, 100);
        QApplication::processEvents();
        auto *title = graph.findChild<QLabel *>("graphChapterTitle");
        require(title->text().endsWith(QChar(0x2026)) && title->text().size() < longTitle.size()
                        && title->height() < 2 * title->fontMetrics().lineSpacing(),
                "A long chapter title did not elide on one line");
        graph.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
        QApplication::processEvents();
        PaintCountingObserver graphPaints, barPaints, titlePaints;
        graph.installEventFilter(&graphPaints);
        bars->installEventFilter(&barPaints);
        title->installEventFilter(&titlePaints);
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
        QApplication::processEvents();
        require(graphPaints.paints == 0 && barPaints.paints == 0 && titlePaints.paints == 0,
                "Repeated Stats data and progress repainted the graph");
        auto changedChapters = chapters;
        ++changedChapters[20].words;
        graph.setData(changedChapters, { 20, -1, 1, 1 }, true, {});
        QApplication::processEvents();
        require(barPaints.paints > 0, "Changed chapter word count did not repaint the bars");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        require(title->text() == "The Second Voyage", "The chapter title is missing");
        // Nickel's count: chapter page 4 of 10 is 40%, book page 26 of 100 is 26%.
        require(text("graphChapterPercent") == kobalt::strings::percentage(40)
                        && text("graphChapterFigure") == "7"
                        && text("graphChapterUnit") == get("stats.pages_left"),
                "Chapter progress differs from the shared display rule");
        require(text("graphChapterPosition") == get("stats.page_of").arg(4).arg(10),
                "Chapter page position is missing");
        require(text("graphNextChapter")
                        == get("chapter_graph.next_chapter").arg(12).arg(get("common.pages")),
                "Next chapter length is missing");
        require(text("graphBookPercent") == kobalt::strings::percentage(26),
                "Book progress disagrees with the current page");
        require(text("graphBookFigure") == "75", "Book pages remaining omit the displayed page");
        graph.setChapterNumber(13, 24);
        graph.setReading(23, 35706, -1, -1, 17);
        require(text("graphSessionDetail") == get("stats.page_turns").arg(17),
                "Session page turns are missing");
        graph.setReading(23, 35706, -1, -1, 1);
        require(text("graphSessionDetail") == get("stats.page_turn").arg(1),
                "A changed turn count did not update without a minute change");
        graph.setReading(23, 35706);
        require(text("graphSessionDetail") == get("stats.page_turns").arg(0),
                "A new session did not clear its displayed page turns");
        require(text("graphChapterNumber") == get("stats.contents_position").arg(13).arg(24)
                        && text("graphSessionFigure") == "23" && text("graphBookDetail").isEmpty(),
                "Chapter number or session is missing, or the book cell kept the word count");
        // The word totals label the chart, between the bars and the cells.
        // Counts use the interface's English grouping.
        const auto chapterWords =
                get("stats.words").arg(kobalt::strings::count(chapters[20].words));
        require(text("graphChapterWords") == get("stats.chapter_words").arg(13).arg(chapterWords)
                        && text("graphBookWords")
                                == get("stats.main_words")
                                           .arg(get("stats.words").arg(QStringLiteral("35,706"))),
                "The word totals below the chart are missing");
        auto singleWord = chapters;
        singleWord[20].words = 1;
        graph.setData(singleWord, { 20, -1, 1, 1 }, true, {});
        graph.setReading(23, 1);
        require(text("graphChapterWords")
                                == get("stats.chapter_words").arg(13).arg(get("words.count_one"))
                        && text("graphBookWords")
                                == get("stats.main_words").arg(get("words.count_one")),
                "Stats must use the singular for a one-word chapter or book");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setReading(23, 35706);
        graph.setChapterNumber(0, 24);
        require(text("graphChapterWords") == get("stats.this_chapter_words").arg(chapterWords),
                "A position before the contents named a chapter number");
        graph.setChapterNumber(13, 24);
        graph.setData(chapters, { 20, -1, 1, 1 }, false, {});
        require(text("graphChapterWords").isEmpty(),
                "The chapter's word total did not wait for the counts");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        for (int width : { 758, 1072, 1448 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            QApplication::processEvents();
            const auto *bars = graph.findChild<QWidget *>("chapterBars");
            const auto *left = graph.findChild<QLabel *>("graphChapterWords");
            const auto *right = graph.findChild<QLabel *>("graphBookWords");
            const auto *cell = graph.findChild<QWidget *>("graphChapterCell");
            require(left->y() >= bars->geometry().bottom() && left->y() == right->y()
                            && left->geometry().bottom() < cell->y()
                            && left->geometry().right() < right->x()
                            && kobalt::qt::textWidth(right->fontMetrics(), right->text())
                                    <= right->width(),
                    "The word totals overlap the chart, the cells or each other");
        }
        for (int width : { 758, 1072, 1448 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            graph.setProgress("Large book", 1, 3500, 3500, 1, 10000);
            QApplication::processEvents();
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *cell = graph.findChild<QWidget *>(name);
                const auto *figure = cell->findChildren<QLabel *>().at(2),
                           *unit = cell->findChildren<QLabel *>().at(3),
                           *detail = cell->findChildren<QLabel *>().at(4);
                require(figure->width()
                                >= kobalt::qt::textWidth(figure->fontMetrics(), figure->text()),
                        "Stats clips a large figure");
                require(unit->geometry().right() < cell->width() - chrome::inset + 1,
                        "A figure unit runs past its cell");
                // A single-line label draws a line break as a missing glyph.
                for (const auto *label : { unit, detail })
                    require(!label->text().contains('\n') || label->wordWrap(),
                            "A two-line Stats unit or detail does not break its line");
                // The same padding sits above the caption and below the last line.
                require(cell->findChildren<QLabel *>().at(0)->y() == chapterMetrics::cellPadding
                                && detail->geometry().bottom() + 1 + chapterMetrics::cellPadding
                                        <= cell->height(),
                        "A Stats cell lost its padding");
            }
        }
        // Times at the session's pace fit on one line from the Clara up, and
        // wrap evenly on narrower screens instead of shortening.
        graph.setReading(23, 35706, 45 * 60000, (12 * 60 + 45) * 60000);
        for (int width : { 758, 1072, 1264 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            QApplication::processEvents();
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *detail =
                        graph.findChild<QWidget *>(name)->findChildren<QLabel *>().at(4);
                const auto lines = detail->text().split('\n');
                require(!detail->text().contains(QChar(0x2026))
                                && lines.size() <= chapterMetrics::detailLines
                                && (width < 1072 || lines.size() == 1),
                        "A Stats detail was cut off or wrapped on a wide screen");
                for (const auto &line : lines)
                    require(kobalt::qt::textWidth(detail->fontMetrics(), line) <= detail->width(),
                            "A Stats detail line is wider than its cell");
            }
        }
        require(text("graphBookDetail")
                        == get("stats.time_left").arg(get("stats.duration_hours").arg(12).arg(45)),
                "Book time left is missing");
        // On the Nia the hours use a clock format instead of wrapping.
        graph.setReading(23, 35706, 45 * 60000, (12 * 60 + 5) * 60000);
        graph.resize(758, chapterMetrics::graphHeight);
        QApplication::processEvents();
        require(text("graphBookDetail")
                                == get("stats.time_left")
                                           .arg(get("stats.duration_clock").arg(12).arg("05"))
                        && text("graphNextChapter")
                                == get("stats.time_left")
                                           .arg(get("stats.duration_minutes").arg(45)),
                "A narrow cell did not use the clock format for hours only");
        graph.setReading(23, 35706);
        graph.resize(1072, chapterMetrics::graphHeight);
        // At its own density a Nia has the Clara's physical layout, so every
        // detail fits on one line, as it does on the Clara.
        for (const int ppi : { 212, 227 }) {
            kobalt::ui::setDensity(ppi);
            kobalt::ChapterGraph scaled(&host);
            scaled.resize(ppi == 212 ? 758 : 1404, chapterMetrics::graphHeight);
            scaled.setData(chapters, { 20, -1, 1, 1 }, true, {});
            scaled.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
            scaled.setReading(23, 35706, 45 * 60000, (12 * 60 + 45) * 60000);
            scaled.open();
            QApplication::processEvents();
            require(scaled.height() >= int(chapterMetrics::graphHeight)
                            && int(chapterMetrics::cellHeight) == kobalt::ui::px(253),
                    "Stats did not scale its height");
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *cell = scaled.findChild<QWidget *>(name);
                const auto labels = cell->findChildren<QLabel *>();
                require(cell->height() == int(chapterMetrics::cellHeight)
                                && labels.at(0)->y() == int(chapterMetrics::cellPadding),
                        "A scaled Stats cell lost its size or padding");
                require(!labels.at(4)->text().contains('\n')
                                && !labels.at(4)->text().contains(QChar(0x2026))
                                && kobalt::qt::textWidth(labels.at(4)->fontMetrics(),
                                                         labels.at(4)->text())
                                        <= labels.at(4)->width(),
                        "A Stats detail did not fit one line at its own density");
            }
        }
        kobalt::ui::setDensity(300);
        graph.setProgress("Last chapter", 1, 1, 0, 0, 1);
        require(text("graphNextChapter") == get("stats.last_chapter"),
                "Last chapter still names a next chapter");
        // Without shared counts, Stats charts chapters by their length in pages.
        const auto lengths = kobalt::chapterPageLengths({ { "One", "a", 0 },
                                                          { "Two", "b", 4 },
                                                          { "Part", "c", 4 },
                                                          { "Lost", "d", -1 },
                                                          { "End", "e", 9 } },
                                                        12);
        require(lengths.size() == 5 && lengths[0].words == 4 && lengths[1].words == 5
                        && lengths[2].words == 5 && lengths[3].words == 0 && lengths[4].words == 3,
                "Page lengths did not follow the chapter starts");
        require(kobalt::chapterPageLengths({ { "Lost", "a", -1 } }, 12).isEmpty(),
                "Chapters without pages gave a chart");
        graph.setData({}, {}, true, {});
        require(message->isVisible()
                        && message->text()
                                == kobalt::strings::get(
                                        "chapter_graph.no_chapter_lengths_available")
                        && !bars->isVisible(),
                "Empty completed counts appeared as loading or stale bars");
    }
    {
        using namespace kobalt;
        namespace cm = ui::metrics::chapters;
        const QVector<ChapterLink> balanced{ { "One", "a", 0, 0, 1000 },
                                             { "Two", "b", 1, 0, 1000 },
                                             { "Three", "c", 2, 0, 1000 } };
        auto uneven = balanced;
        uneven.last().words = 10000;
        for (const int ppi : { 300, 227 }) {
            ui::setDensity(ppi);
            for (const qreal textScale : { 1.0, 1.5 }) {
                ui::setLargeText(textScale);
                for (const QSize design :
                     { QSize(1072, 1448), QSize(1264, 1680), QSize(1855, 2474), QSize(1448, 1072),
                       QSize(720, 1600), QSize(1600, 720) }) {
                    const bool phone = qMin(design.width(), design.height()) == 720;
                    if (phone && textScale > 1)
                        continue; // Phone mode supports 100% interface text.
                    const int controls = ui::px(phone ? 224 : 300);
                    QWidget host;
                    host.resize(ui::px(design.width()), ui::px(design.height()));
                    ChapterGraph graph(&host, phone);
                    graph.resize(host.width(), cm::graphHeight);
                    graph.setAvailableHeight(host.height() - controls);
                    graph.setData(balanced, {}, true, {});
                    graph.setChapterNumber(4, 385);
                    graph.setProgress("Chapter I", 1, 24, 24, 1, 240);
                    auto *bars = graph.findChild<QWidget *>("chapterBars");
                    host.show();
                    graph.open();
                    const auto *contents = graph.findChild<QLabel *>("graphChapterNumber");
                    const auto *page = graph.findChild<QLabel *>("graphChapterPosition");
                    const auto *separator = graph.findChild<QLabel *>("graphPositionSeparator");
                    require(contents->isVisible() != phone && separator->isVisible() != phone
                                    && page->isVisible(),
                            "Phone Stats keeps a contents count or loses its chapter page");
                    require(!phone
                                    || (page->x() == int(ui::metrics::chrome::inset)
                                        && qt::textWidth(page->fontMetrics(), page->text())
                                                <= page->width()),
                            "The phone chapter page is clipped or keeps the hidden count's gap");
                    const int bottom = graph.geometry().bottom();
                    const int balancedHeight = bars->height();
                    graph.setData(uneven, {}, true, {});
                    require(graph.geometry().bottom() == bottom,
                            "Chart growth moved the bottom edge into the navigation bar");
                    const bool larger = qMin(design.width(), design.height()) > 1072;
                    require(larger ? bars->height() > balancedHeight
                                   : bars->height() == balancedHeight,
                            "Chart growth ignores physical screen size or chapter lengths");
                    require(graph.height() <= host.height() - controls,
                            "Stats overlaps the reserved toolbars");
                    require(bars->y() == int(cm::rowHeight) + int(cm::barsTop),
                            "The graph lost its top padding");
                    for (const auto *name :
                         { "graphChapterCell", "graphBookCell", "graphSessionCell" })
                        require(graph.findChild<QWidget *>(name)->height() == int(cm::cellHeight),
                                "Chart growth shrank a Stats cell");
                }
            }
        }
        ui::setDensity(300);
        ui::setLargeText(1);
    }
    {
        using namespace kobalt;
        using namespace kobalt::ui;
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        ChoiceScreen picker(&host);
        QVector<Choice> choices;
        for (int i = 0; i < 25; ++i)
            choices.append({ QString("Font %1").arg(i), QString("Family %1").arg(i),
                             QString("font%1").arg(i) });
        const auto bytesBeforeBrowsing = privateInterfaceFontBytes();
        picker.setDropdownGeometry(QRect(0, 200, 1072, picker.fontPanelHeight()));
        picker.showChoices("Font", choices, {}, ChoiceScreen::Mode::Fonts);
        auto *next = picker.findChild<QPushButton *>("fontPagerNext");
        auto *previous = picker.findChild<QPushButton *>("fontPagerPrevious");
        require(next && previous, "Font picker lacks paging controls");
        int selectionChanges = 0;
        picker.changed = [&] { ++selectionChanges; };
        picker.selectValue(choices[0].value);
        picker.selectValue(choices[1].value);
        picker.selectValue(choices[1].value);
        require(selectionChanges == 3 && !picker.findChild<QPushButton *>("font0")->isChecked()
                        && picker.findChild<QPushButton *>("font1")->isChecked(),
                "Each confirmed font selection must update the checkmark and notify its caller");
        picker.changed = {};
        const auto selectedPage = picker.grab().toImage();
        picker.showChoices("Font", choices, choices[1].value, ChoiceScreen::Mode::Fonts);
        require(selectedPage == picker.grab().toImage(),
                "Changing the font selection must paint the same page as opening at that font");

        for (int page = 0; page < 3; ++page) {
            app.processEvents();
            int visible = 0;
            QVector<QRect> rectangles;
            for (int i = 0; i < choices.size(); ++i) {
                auto *button = picker.findChild<QPushButton *>(choices[i].name);
                if (!button || !button->isVisible())
                    continue;
                require((i / 12) == page, "Grid skipped or repeated a font");
                const auto *name = picker.findChild<QLabel *>(choices[i].name + "Title");
                require(name && name->font().family() == chromeFont().family(),
                        "Font browsing used the candidate family to paint its name");
                require(picker.rect().contains(button->geometry()), "Grid cell escaped the panel");
                for (const auto &rect : rectangles)
                    require(!rect.intersects(button->geometry()), "Grid cells overlap");
                rectangles.append(button->geometry());
                ++visible;
            }
            require(visible == (page < 2 ? 12 : 1), "Grid page capacity is wrong");
            require(next->isEnabled(), "Grid last-page boundary is wrong");
            if (page < 2)
                next->click();
        }
        for (int turn = 0; turn < 2; ++turn)
            previous->click();
        previous->click();
        next->click();
        for (const QSize size : { QSize(1072, picker.fontPanelHeight()), QSize(600, 450) }) {
            picker.setFontGeometry(QRect(QPoint(), size));
            app.processEvents();
            for (int i = 0; i < 12; ++i) {
                auto *cell = picker.findChild<QPushButton *>(choices[i].name);
                require(cell && cell->isVisible() && picker.rect().contains(cell->geometry()),
                        "Grid clips a cell after resize");
            }
        }
        require(privateInterfaceFontBytes() == bytesBeforeBrowsing,
                "Browsing or resizing the font picker retained candidate font bytes");
        require(picker.findChild<QPushButton *>("font0")->width() == picker.width() / 3
                        && picker.findChild<QPushButton *>("font1")->width() == picker.width() / 3,
                "Default slots must each occupy a third of a row");
        bool finished = false;
        picker.back = [&] { finished = true; };
        auto *done = picker.findChild<QPushButton *>("fontClose");
        require(done && done->isVisible(), "Missing close button");
        require(done->text().isEmpty() && done->width() <= metrics::choices::pickerHeader,
                "Close cell is not a compact icon button");
        for (const bool pressed : { false, true }) {
            done->setDown(pressed);
            const auto image = done->grab().toImage();
            const auto background =
                    done->palette().color(pressed ? QPalette::WindowText : QPalette::Window);
            for (int x = image.width() / 4; x < 3 * image.width() / 4; ++x)
                require(QColor::fromRgba(image.pixel(x, image.height() - 1)) == background,
                        "Close button draws a stray bottom rule");
        }
        done->setDown(false);
        done->click();
        require(finished, "Close button did not close the picker");
        const QVector<Choice> sections{
            { "Libron", "Libron", "recommended", "Recommended Fonts" },
            { "Ancizar Serif", "NV Ancizar Serif", "ancizar", "Recommended Fonts" },
            { "System", "System", "system", "System Fonts" },
            { "Personal", "Personal", "personal", "Sideloaded Fonts" },
            { "Arabic", "Noto Naskh Arabic", "arabic", "Supplemental Fonts" }
        };
        picker.setFontGeometry(QRect(0, 0, 1072, picker.fontPanelHeight()));
        picker.showChoices("Font", sections, "NV Ancizar Serif", ChoiceScreen::Mode::Fonts);
        auto *section = picker.findChild<QLabel *>("fontSection");
        require(section && section->text() == "RECOMMENDED FONTS",
                "Font section heading is missing");
        require(picker.findChild<QPushButton *>("ancizar")->isChecked(),
                "Display name changed the stored selection");
        const auto selectedCell = picker.findChild<QPushButton *>("ancizar")->grab().toImage();
        int markerRows = 0;
        for (int y = selectedCell.height() - ui::px(44); y < selectedCell.height() - ui::px(12);
             ++y) {
            bool visibleInk = false;
            for (int x = selectedCell.width() - ui::px(44); x < selectedCell.width() - ui::px(12);
                 ++x)
                visibleInk |= QColor::fromRgba(selectedCell.pixel(x, y))
                        == picker.palette().color(QPalette::Window);
            if (visibleInk)
                ++markerRows;
        }
        require(markerRows >= ui::px(10), "Font label covers the active-font checkmark");
        QString chosen;
        picker.selected = [&](const QString &value) { chosen = value; };
        picker.findChild<QPushButton *>("ancizar")->click();
        require(chosen == "NV Ancizar Serif" && fontDisplayName(chosen) == "Ancizar Serif",
                "Picker changed the font identifier");
        for (int i = 2; i < sections.size(); ++i) {
            next->click();
            app.processEvents();
            require(section->text() == sections[i].section.toUpper(),
                    "Pager skipped a font section");
            auto *cell = picker.findChild<QPushButton *>(sections[i].name);
            require(cell && cell->isVisible(), "Section page lost its first font");
            cell->click();
            require(chosen == sections[i].value, "Section page chose a font from another page");
        }
        require(next->isEnabled(), "Supplemental page cannot wrap to the first section");
        const auto sparse = picker.grab().toImage();
        const auto paper = picker.palette().color(QPalette::Window);
        const auto ink = picker.palette().color(QPalette::WindowText);
        for (int y = 0; y < metrics::chrome::heavyRule; ++y)
            for (int x = 0; x < sparse.width(); ++x)
                require(QColor::fromRgba(sparse.pixel(x, y)) == ink,
                        "Font panel top rule has a gap");
        const int emptyY = picker.height() / 2;
        for (const int x : { 0, sparse.width() - 1 })
            require(QColor::fromRgba(sparse.pixel(x, emptyY)) == paper,
                    "Sparse font page has an outer side border");
        require(QColor::fromRgba(
                        sparse.pixel(sparse.width() / 2, metrics::choices::pickerHeader - 1))
                        == paper,
                "Font header has an unwanted bottom rule");
        choices[3].label = "Atkinson Hyperlegible Next";
        choices[3].value = "Libron";
        picker.showChoices("Font", choices, {}, ChoiceScreen::Mode::Fonts);
        auto *longName = dynamic_cast<SampleLabel *>(picker.findChild<QWidget *>("font3Title"));
        require(longName && longName->isVisible(), "Long font name is missing from the grid");
        const auto namePixels =
                longName->parentWidget()->grab().toImage().copy(longName->geometry());
        int nameBands = 0;
        bool previousInk = false;
        for (int y = 0; y < namePixels.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < namePixels.width(); ++x)
                ink |= qGray(namePixels.pixel(x, y)) < 128;
            if (ink && !previousInk)
                ++nameBands;
            previousInk = ink;
        }
        require(nameBands == 2, "The font grid leaves insufficient height for a two-line name");
        choices[2].placeholder = true;
        picker.showChoices("Font", choices, {}, ChoiceScreen::Mode::Fonts);
        require(!picker.findChild<QLabel *>("font2Title")->isVisible(),
                "Placeholder label covers its circle");
        picker.showChoices("Header size",
                           { { "Off", "off", "sizeOff" },
                             { "Small", "small", "sizeSmall" },
                             { "Large", "large", "sizeLarge" } },
                           "small", ChoiceScreen::Mode::Sizes);
        require(picker.findChild<QLabel *>("sizeLargeTitle")->isVisible(),
                "Reused placeholder cell hid a size label");
    }
    {
        using namespace kobalt;
        using namespace kobalt::ui;
        QWidget host;
        host.resize(1072, 1448);
        host.show();
        ChoiceScreen picker(&host);
        picker.setGeometry(20, 20, 600, 4 * metrics::choices::fontRowHeight);
        const QVector<Choice> choices{ { "Off", "off", "headerOff" },
                                       { "Small", "small", "headerSmall" },
                                       { "Medium", "medium", "headerMedium" },
                                       { "Large", "large", "headerLarge" } };
        picker.showChoices("Header size", choices, "large", ChoiceScreen::Mode::Sizes);
        app.processEvents();
        // The size dropdown has a two-pixel outline above its first choice.
        int bottom = 2;
        for (const auto &choice : choices) {
            auto *button = picker.findChild<QPushButton *>(choice.name);
            require(button && button->isVisible(), "Size selector hid an available choice");
            require(button->geometry().top() == bottom, "Size selector left a gap between choices");
            bottom = button->geometry().bottom() + 1;
        }
        require(picker.findChild<QPushButton *>("headerLarge")->isChecked(),
                "Size selector lost its selected value");
        auto *current = dynamic_cast<ListRow *>(picker.findChild<QWidget *>("headerLarge"));
        require(current && current->titleLabel()->font().pixelSize() == int(metrics::text::body),
                "Size selector text is smaller than its control");
        const auto selectedImage = current->grab().toImage();
        current->setAccessory(ListRow::None{});
        require(current->grab().toImage() != selectedImage,
                "Size selector has no checkmark on its current choice");
    }
    // Compare visible mixed-case ink across the bundled families, independent
    // of their claimed font metrics. Use the same sample sizing as the picker.
    QStringList readingFamilies;
    for (const auto &file :
         QDir(kobalt::test::readerAssets().file("fonts/ebook-core")).entryList({ "*.ttf" })) {
        const auto id = QFontDatabase::addApplicationFont(kobalt::test::readerFontCopies().file(
                "ebook-core/" + file, kobalt::test::readerAssets().fontData("ebook-core/" + file)));
        require(id >= 0, "Core font could not be registered for optical check");
        const auto families = QFontDatabase::applicationFontFamilies(id);
        for (const auto &family : families)
            require(kobalt::ui::registerPrivateInterfaceFont(
                            kobalt::test::readerFontCopies().file(
                                    "ebook-core/" + file,
                                    kobalt::test::readerAssets().fontData("ebook-core/" + file)),
                            family),
                    "Core font could not be retained for optical check");
        readingFamilies.append(families);
    }
    readingFamilies.removeDuplicates();
    for (const auto &face : readingFamilies) {
        const auto font = kobalt::ui::fontSample(face);
        require(QFontInfo(font).family() == face, "Optical font check used a fallback");
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(Qt::white);
        {
            QPainter painter(&image);
            painter.setFont(font);
            painter.setPen(Qt::black);
            const auto glyphs = kobalt::ui::renderPrivateText("Hox", font, 0);
            require(glyphs.missingGlyphs == 0, "Optical sample lost a glyph");
            painter.drawImage(QPoint(10, 70) + glyphs.origin, glyphs.image);
        }
        int top = 100, bottom = -1;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qGray(image.pixel(x, y)) < 128) {
                    top = qMin(top, y);
                    bottom = y;
                    break;
                }
        require(qAbs(bottom - top + 1 - kobalt::ui::metrics::choices::sampleInkHeight) <= 2,
                "Font preview has inconsistent visible size");
    }
    const auto nativeFont = QApplication::font();
    // Regular and Bold share their legacy family names on Qt 5 and Qt 6.
    // The interface registers the bundled faces unchanged.
    const QString nativeFamily = "IBM Plex Sans";
    const QString chromeFamily = "IBM Plex Mono";
    require(kobalt::ui::interfaceFontFamily() == nativeFamily,
            "The interface did not register Plex Sans");
    require(QFontInfo(kobalt::ui::interfaceFont()).family() == nativeFamily,
            "The interface resolved another font");
    require(QFontInfo(kobalt::ui::chromeFont()).family() == chromeFamily,
            "Chrome did not register Plex Mono");
    require(QFontInfo(kobalt::ui::interfaceFont()).weight() == QFont::Normal,
            "Controls did not resolve Plex Regular");
    require(QFontInfo(kobalt::ui::chromeFont()).weight() == QFont::Normal,
            "Chrome did not resolve Plex Regular");
    auto boldUi = kobalt::ui::interfaceFont();
    boldUi.setBold(true);
    require(QFontInfo(boldUi).family() == nativeFamily,
            "Bold interface text resolved another family");
    require(QFontInfo(boldUi).weight() == QFont::Bold,
            "Bold interface text did not resolve Plex Bold");
    require(QApplication::font() == nativeFont,
            "The interface changed the native application font");

    // Heavier interface text applies to shown widgets that the private
    // renderer draws. Layout stays the same, and switching back draws the
    // same pixels. Text that Qt draws itself keeps the regular faces.
    {
        using namespace kobalt::ui;
        QWidget host;
        host.setFont(interfaceFont());
        // As the reader window does, so style sheet fonts stay unhinted on Qt 5.2.
        keepInterfaceUnhinted(&host);
        styleRoot(&host);
        auto *plain = new InterfaceLabel("Swipe along edges to adjust frontlight", &host);
        plain->setGeometry(10, 10, 880, 60);
        auto *rich = new InterfaceLabel("<b>Chapter</b> 12 of 40", &host);
        rich->setTextFormat(Qt::RichText);
        rich->setGeometry(10, 80, 880, 60);
        auto *caption = new InterfaceLabel("12 pages left", &host);
        caption->setFont(captionFont());
        setTreeLook(caption, looks::caption());
        caption->setGeometry(10, 150, 880, 60);
        auto *brand = new InterfaceLabel("Kobalt", &host);
        setTreeLook(brand, looks::brand(48));
        brand->setGeometry(10, 220, 880, 90);
        // A label's own look keeps the font of its rules.
        auto *styled = new InterfaceLabel("12 pages left", &host);
        setTreeLook(styled, looks::caption());
        styled->setGeometry(10, 150, 880, 60);
        auto *explicitFont = new InterfaceLabel("12 pages left", &host);
        explicitFont->setFont(chromeFont(22));
        explicitFont->setGeometry(10, 150, 880, 60);
        auto *native = new QLabel("Swipe along edges to adjust frontlight", &host);
        native->setGeometry(10, 240, 880, 60);
        // Dictionary and link panels keep a laid-out document.
        auto *paged = new PagedText(&host);
        paged->setTextFont(interfaceFont(28));
        paged->setHtml("<p>Swipe along edges to adjust frontlight</p>");
        paged->setGeometry(10, 150, 880, 120);
        const QVector<QWidget *> labels{ plain, rich, caption, brand, styled, explicitFont, paged };
        host.resize(900, 320);
        host.show();
        app.processEvents();
        // Render on white: captions have a transparent background.
        const auto ink = [](QWidget *widget) {
            QImage image(widget->size(), QImage::Format_RGB32);
            image.fill(Qt::white);
            widget->render(&image);
            double sum = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    sum += 255 - qGray(image.pixel(x, y));
            return sum / 255;
        };
        const auto measure = [&] {
            QVector<double> values;
            for (auto *widget : labels)
                values.append(ink(widget));
            return values;
        };
        const auto regular = measure();
        const auto nativeInk = ink(native);
        const auto hint = plain->sizeHint();
        const auto richHint = rich->sizeHint();
        QVector<QRect> rectangles;
        QVector<QString> families;
        QVector<int> fontSizes;
        for (auto *widget : labels) {
            rectangles.append(widget->geometry());
            families.append(QFontInfo(widget->font()).family());
            fontSizes.append(widget->font().pixelSize());
        }
        const auto fits = [](QWidget *widget) {
            const auto hint = widget->sizeHint();
            return hint.width() <= widget->width() && hint.height() <= widget->height();
        };
        require(fits(plain) && fits(rich), "Regular text does not fit its widget");
        const auto regularPixels = plain->grab().toImage();
        require(interfaceWeight() == 0, "Regular font fixture changed its weight");
        kobalt::ChapterGraph graph(&host);
        graph.resize(900, kobalt::ui::metrics::chapters::graphHeight);
        graph.setProgress("A chapter with a title that needs layout", 4, 10, 12, 25, 100);
        auto *graphTitle = graph.findChild<QLabel *>("graphChapterTitle");
        for (int round = 0; round < 2; ++round) {
            require(setInterfaceWeight(heavierTextSteps), "Heavier text did not replace the faces");
            require(!setInterfaceWeight(heavierTextSteps),
                    "The same weight replaced the faces again");
            refreshInterfaceText(&host);
            app.processEvents();
            graphTitle->setGeometry(0, 0, 1, 1);
            graph.setProgress("A chapter with a title that needs layout", 4, 10, 12, 25, 100);
            const auto *position = graph.findChild<QLabel *>("graphChapterPosition");
            const auto *mode = graph.findChild<QPushButton *>("graphMode");
            require(graphTitle->width() > 1
                            && !graphTitle->geometry().intersects(position->geometry())
                            && !graphTitle->geometry().intersects(mode->geometry())
                            && kobalt::ui::interfaceTextWidth(graphTitle->text(),
                                                              graphTitle->font())
                                    <= graphTitle->width(),
                    "Heavier interface text did not lay out unchanged Stats progress");
            require(interfaceWeight() == heavierTextSteps
                            && QFontInfo(interfaceFont()).family() == nativeFamily
                            && QFontInfo(chromeFont()).family() == chromeFamily,
                    "Heavier text changed the family");
            const auto heavier = measure();
            require(ink(native) == nativeInk, "Qt drew its own text heavier");
            require(paged->textFont().pixelSize() == 28,
                    "Paged text lost its size when the faces changed");
            for (int index = 0; index < labels.size(); ++index) {
                std::printf("interface weight: widget %d ink %+.1f%%\n", index,
                            100 * (heavier[index] / regular[index] - 1));
                require(heavier[index] > regular[index] * 1.02
                                && heavier[index] < regular[index] * 1.3,
                        "A widget did not draw moderately heavier text");
            }
            for (int index = 0; index < labels.size(); ++index) {
                require(labels[index]->geometry() == rectangles[index],
                        "Heavier text moved a widget");
                require(QFontInfo(labels[index]->font()).family() == families[index]
                                && labels[index]->font().pixelSize() == fontSizes[index],
                        "Heavier text changed a widget font family or size");
            }
            require(fits(plain) && fits(rich), "Heavier text does not fit its widget");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            // Qt5 grid fitting can change advances without changing the stored
            // font metrics.
            require(plain->sizeHint().height() == hint.height()
                            && rich->sizeHint().height() == richHint.height(),
                    "Heavier text changed a line height");
#else
            require(plain->sizeHint() == hint && rich->sizeHint() == richHint,
                    "Heavier text changed the layout");
#endif
            require(setInterfaceWeight(0), "Regular text did not replace the faces");
            refreshInterfaceText(&host);
            app.processEvents();
            graphTitle->setGeometry(0, 0, 1, 1);
            graph.setProgress("A chapter with a title that needs layout", 4, 10, 12, 25, 100);
            require(graphTitle->width() > 1
                            && !graphTitle->geometry().intersects(position->geometry())
                            && !graphTitle->geometry().intersects(mode->geometry())
                            && kobalt::ui::interfaceTextWidth(graphTitle->text(),
                                                              graphTitle->font())
                                    <= graphTitle->width(),
                    "Regular interface text did not lay out unchanged Stats progress");
            require(plain->grab().toImage() == regularPixels && measure() == regular,
                    "Regular text did not return to its pixels");
        }
    }

    require(kobalt::ui::metrics::reading::textPixels(24, false) == 24
                    && kobalt::ui::metrics::reading::textPixels(24, true) == 24
                    && kobalt::ui::metrics::reading::textPixels(26, false) == 26
                    && kobalt::ui::metrics::reading::textPixels(26, true) == 26
                    && kobalt::ui::metrics::reading::textPixels(28, false) == 28
                    && kobalt::ui::metrics::reading::textPixels(28, true) == 28,
            "Header and footer checkpoint sizes must match");
    require(kobalt::ui::metrics::reading::stripHeight(24) == 48
                    && kobalt::ui::metrics::reading::stripHeight(25) == 48
                    && kobalt::ui::metrics::reading::stripHeight(26) == 48
                    && kobalt::ui::metrics::reading::stripHeight(28) == 56
                    && kobalt::ui::metrics::reading::stripHeight(48) == 96
                    && kobalt::ui::metrics::reading::stripHeight(26, 12) == 60,
            "Chrome strips do not reserve enough room for large text");
    // Exercise the final styled layout, not only the constructor's size hints.
    {
        using namespace kobalt::ui;
        const auto originalStyle = app.styleSheet();
        const int originalDensity = density();
        app.setStyleSheet("QSlider { min-height: 80px; max-height: 80px; }");
        for (const int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            QWidget host;
            // Wide enough for a side caption at every density; narrower rows
            // stack their caption above the controls and grow taller.
            host.resize(900, metrics::control::stepSize);
            auto *rows = new QVBoxLayout(&host);
            rows->setContentsMargins(0, 0, 0, 0);
            auto *slider = sliderRow(&host, rows, "density-slider", "density-value", "Size", "less",
                                     "more", 0, 100, 1, {});
            host.show();
            app.processEvents();
            require(slider->height() == int(metrics::control::sliderHeight),
                    "Setting slider inherits Nickel's unscaled height");
            require(slider->parentWidget()->rect().contains(slider->geometry()),
                    "Setting slider leaves its row");
            require(slider->visibleRegion() == QRegion(slider->rect()),
                    "Setting slider handle is clipped by its row");
            host.hide();
        }
        app.setStyleSheet(originalStyle);
        setDensity(originalDensity);
    }
    // A stylesheet repolish previously flattened label-only stepper buttons.
    for (const bool dark : { false, true })
        for (const auto size : { QSize(1072, 1448), QSize(1448, 1072) }) {
            using namespace kobalt::ui;
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.resize(size);
            styleRoot(&host);
            auto *rows = new QVBoxLayout(&host);
            rows->setContentsMargins(metrics::panel::contentMargins);
            rows->setSpacing(metrics::control::rowGap);
            auto *level = sliderRow(&host, rows, "level", "value", "Brightness", "less", "more", 0,
                                    100, 1, {});
            auto *actions = horizontalRow();
            rows->addLayout(actions);
            auto *keep = new Button("Keep settings", &host);
            auto *restore = new Button("Restore defaults", &host);
            setLook(keep, looks::outlined());
            setLook(restore, looks::primary());
            actions->addWidget(keep);
            actions->addWidget(restore);
            rows->addStretch(1);
            host.show();
            app.processEvents();
            for (int pass = 0; pass < 2; ++pass) {
                styleRoot(&host);
                restyleTree(&host);
                level->hide();
                app.processEvents();
                level->show();
                app.processEvents();
                for (auto *button :
                     { static_cast<StepButton *>(host.findChild<QPushButton *>("less")),
                       static_cast<StepButton *>(host.findChild<QPushButton *>("more")) }) {
                    require(button->size() == QSize(72, 72), "Styled step button is not square");
                    int clicks = 0;
                    const auto connection =
                            QObject::connect(button, &QPushButton::clicked, [&] { ++clicks; });
                    for (const auto point :
                         { QPoint(2, 2), QPoint(69, 2), QPoint(2, 69), QPoint(69, 69) }) {
                        QMouseEvent press(QEvent::MouseButtonPress, point,
                                          button->mapToGlobal(point), Qt::LeftButton,
                                          Qt::LeftButton, Qt::NoModifier);
                        QMouseEvent release(QEvent::MouseButtonRelease, point,
                                            button->mapToGlobal(point), Qt::LeftButton,
                                            Qt::NoButton, Qt::NoModifier);
                        QApplication::sendEvent(button, &press);
                        QApplication::sendEvent(button, &release);
                    }
                    QObject::disconnect(connection);
                    require(clicks == 4, "Stepper corners do not accept taps");
                    require(host.rect().contains(
                                    QRect(button->mapTo(&host, QPoint()), button->size())),
                            "Step button leaves its panel");
                }
                require(keep->height() == restore->height() && keep->y() == restore->y(),
                        "Paired actions have different heights or alignment");
            }
            host.hide();
        }
    // "Currently:" and its value stay whole, apart and on one line when the
    // text is too wide for the caption column, as "11.5 pt" is at 150% text.
    for (const qreal scale : { 1.0, 1.5 }) {
        using namespace kobalt::ui;
        const qreal originalScale = textScale();
        setLargeText(scale);
        QWidget host;
        host.resize(1072, 1448);
        styleRoot(&host);
        auto *rows = new QVBoxLayout(&host);
        rows->setContentsMargins(metrics::panel::contentMargins);
        sliderRow(&host, rows, "size", "size-value", "Text size", "less", "more", 12, 96, 1, {});
        rows->addStretch(1);
        auto *prefix = host.findChild<QLabel *>("sizeCurrentPrefix");
        auto *value = host.findChild<QLabel *>("size-value");
        require(prefix && value, "The slider row has no Currently line");
        value->setText("11.5 pt");
        host.show();
        app.processEvents();
        require(!host.findChild<QWidget *>("size")
                         ->parentWidget()
                         ->property("caption_stacked")
                         .toBool(),
                "The slider row stacked its caption on a six-inch screen");
        require(prefix->width() >= prefix->sizeHint().width(),
                "The Currently prefix is narrower than its text, which clips the colon");
        require(value->width() >= value->sizeHint().width(),
                "The current value is narrower than its text");
        require(value->x() >= prefix->geometry().right() + 1 + px(6),
                "The current value has no gap after the Currently prefix");
        require(prefix->y() == value->y(), "Currently and its value are not on one line");
        require(prefix->parentWidget()->rect().contains(value->geometry()),
                "The current value leaves the caption");
        host.hide();
        setLargeText(originalScale);
    }
    {
        using namespace kobalt::ui;
        QWidget backHost;
        styleRoot(&backHost);
        BackButton back("Back", &backHost);
        back.setFont(kobalt::ui::interfaceFont());
        back.resize(192, 68);
        // Native styles may supply ButtonText independently of reader text.
        // The custom arrow and caption must both use the reader's ink role.
        QPalette colors = back.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        colors.setColor(QPalette::ButtonText, Qt::white);
        back.setPalette(colors);
        setLook(&back, Look().filled(Tone::Paper).unedged().padded(0));
        back.show();
        app.processEvents();
        const auto image = back.grab().toImage();
        int captionInk = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = metrics::navigation::labelLeft; x < image.width(); ++x)
                captionInk += qGray(image.pixel(x, y)) < 128;
        require(captionInk > 50,
                "Back caption follows the native button palette instead of reader ink");
    }
    {
        using namespace kobalt::ui;
        const auto font = interfaceFont(metrics::chrome::descriptionText);
        const QString text = "Decide what this hardware button should do when you're reading.";
        const int width = interfaceTextWidth(text, font) * 3 / 4;
        const auto balanced = balancedInterfaceText(text, font, width);
        const auto lines = balanced.split('\n');
        require(lines.size() == 2, "Balancing added unnecessary lines");
        require(balanced.simplified() == text.simplified(), "Balancing changed the words");
        require(qAbs(interfaceTextWidth(lines[0], font) - interfaceTextWidth(lines[1], font))
                        < width / 3,
                "Balanced instructions leave a short orphan line");
        for (const auto &line : lines)
            require(interfaceTextWidth(line, font) <= width,
                    "Balanced text exceeds its available width");
        require(balancedInterfaceText(text, font, interfaceTextWidth(text, font)) == text,
                "A single-line heading was changed");
        require(balancedInterfaceText("First paragraph.\n\nSecond paragraph.", font, width)
                        == "First paragraph.\n\nSecond paragraph.",
                "Balancing removed an explicit paragraph break");
        const QString japanese =
                QString::fromUtf8("読書中にこのボタンで何をするか選んでください。");
        auto wrapped = balancedInterfaceText(japanese, font, width / 2);
        require(wrapped.remove('\n') == japanese, "Balancing changed text without word spaces");
    }

    QWidget optionsHost;
    kobalt::ui::styleRoot(&optionsHost);
    kobalt::ui::DescribedOption option(
            "Enable page animations",
            "Sweep between text pages. Images and colour keep their usual refresh.", &optionsHost);
    optionsHost.show();
    option.show();
    app.processEvents();
    {
        kobalt::ui::RadioList list(&optionsHost);
        list.resize(700, 300);
        list.showRows(0, 0);
        auto *row = list.add("pagedRadio", "A choice");
        list.show();

        struct FirstShow : QObject
        {
            QSize size;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                if (event->type() == QEvent::Show)
                    size = static_cast<QWidget *>(object)->size();
                return false;
            }
        } firstShow;

        row->installEventFilter(&firstShow);
        list.showRows(0, 1);
        require(firstShow.size == row->size() && row->width() == list.width(),
                "A radio row must have its list geometry on first show");
        list.setTwoColumns(true);
        list.resize(701, 300);
        auto *right = list.add("rightRadio", "Second");
        auto *last = list.add("lastRadio", "Third");
        list.add("excludedRadio", "Fourth");
        list.setLeftOut(3, true);
        list.showRows(0, -1);
        require(row->width() == 350 && right->x() == 350 && right->width() == 351
                        && last->width() == 701 && last->y() == row->height()
                        && list.options().last()->isHidden(),
                "An unpaired radio row must span both columns when the last choice is excluded");
    }
    for (int width : { 240, 900, 1250 }) {
        option.resize(width, option.heightForWidth(width));
        const auto reference = option.grab().toImage();
        int firstInk = -1, lastInk = -1;
        for (int y = 0; y < reference.height(); ++y)
            for (int x = 60; x < reference.width(); ++x)
                if (qGray(reference.pixel(x, y)) < 128) {
                    if (firstInk < 0)
                        firstInk = y;
                    lastInk = y;
                }
        require(firstInk >= kobalt::ui::px(12) && lastInk >= 0
                        && lastInk < reference.height() - kobalt::ui::px(12),
                "Setting description is too close to a row edge");
    }
    {
        kobalt::ui::DescribedOption sample("Pages", "", &optionsHost);
        auto look = sample.presentation();
        look.valueBelowLabel = true;
        look.leadingIndicator = true;
        sample.setPresentation(look);
        sample.resize(720, sample.heightForWidth(720));
        sample.show();
        const auto firstValueInk = [&](bool halfSpaces) {
            kobalt::ui::DescribedOption::ValueStyle style;
            style.halfSpaces = halfSpaces;
            sample.setValue("123 456", style);
            sample.resize(720, sample.heightForWidth(720));
            app.processEvents();
            const auto image = sample.grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = image.width() / 2; x < image.width() - 4; ++x)
                    if (qGray(image.pixel(x, y)) < 128)
                        return y;
            return -1;
        };
        const int normal = firstValueInk(false), spaced = firstValueInk(true);
        require(normal > 0 && qAbs(normal - spaced) <= 1,
                "Half-spaced page values must stay below their label");
    }
    {
        // Standard text keeps the description at its design offset below the
        // title; only large text makes the title line taller.
        namespace metrics = kobalt::ui::metrics;
        const auto look = option.presentation();
        QFont description = option.font();
        description.setPixelSize(look.descriptionPixels);
        description.setWeight(QFont::Normal);
        description.setItalic(false);
        const int width = 900,
                  textWidth = width - 2 * look.horizontalInset - metrics::settings::labelLeft
                - look.indicatorSize.width() - metrics::settings::toggleGap;
        require(option.heightForWidth(width)
                        == qMax(look.minimumRowHeight,
                                metrics::settings::descriptionTop
                                        + metrics::settings::descriptionBottom
                                        + 2 * metrics::settings::descriptionPadding
                                        + kobalt::ui::wrappedInterfaceTextHeight(
                                                option.accessibleDescription(), description,
                                                textWidth)),
                "Standard text moved the setting description");
    }
    {
        // A radio label's capitals center on its circle at every text size.
        // A word without descenders shows where the capitals sit.
        namespace metrics = kobalt::ui::metrics;
        const auto capitalsBelowCircle = [&optionsHost, &app](qreal scale) {
            kobalt::ui::setLargeText(scale);
            kobalt::ui::RadioList list(&optionsHost);
            list.add("radioCentering", "HIDE");
            list.resize(700, list.heightForWidth(700));
            list.show();
            app.processEvents();
            const auto image = list.grab().toImage();
            const auto inkRows = [&image](int left, int right) {
                int first = -1, last = -1;
                for (int y = 0; y < image.height() - 2; ++y)
                    for (int x = left; x < right; ++x)
                        if (qGray(image.pixel(x, y)) < 128) {
                            if (first < 0)
                                first = y;
                            last = y;
                            break;
                        }
                return (first + last) / 2.0;
            };
            const int circleRight = metrics::chrome::inset + metrics::chrome::checkSize;
            return inkRows(circleRight + metrics::settings::toggleGap, image.width())
                    - inkRows(metrics::chrome::inset, circleRight);
        };
        const qreal standard = capitalsBelowCircle(1), large = capitalsBelowCircle(1.5);
        kobalt::ui::setLargeText(1);
        require(qAbs(standard) <= 1, "A radio label is not centered on its circle");
        require(qAbs(large) <= 1, "Large text moved a radio label away from its circle");
        // A value on the label's line keeps its place while the label is
        // raised, so values line up whatever their labels' descenders.
        const auto valueBelowCircle = [&optionsHost, &app](const QString &label) {
            kobalt::ui::RadioList list(&optionsHost);
            list.add("radioValue", label)->setValue("VALUE");
            list.resize(700, list.heightForWidth(700));
            list.show();
            app.processEvents();
            const auto row = list.grab().toImage();
            const auto inkMiddle = [&row](int left, int right) {
                int first = -1, last = -1;
                for (int y = 0; y < row.height() - 2; ++y)
                    for (int x = left; x < right; ++x)
                        if (qGray(row.pixel(x, y)) < 128) {
                            if (first < 0)
                                first = y;
                            last = y;
                            break;
                        }
                return (first + last) / 2.0;
            };
            const int circleRight = metrics::chrome::inset + metrics::chrome::checkSize;
            return inkMiddle(row.width() / 2, row.width())
                    - inkMiddle(metrics::chrome::inset, circleRight);
        };
        require(qAbs(valueBelowCircle("Title") - valueBelowCircle("Jumpy")) < 1,
                "A radio row's value moved with its raised label");
    }
    kobalt::ui::DescribedOption compactOption("Automatic warmth", {}, &optionsHost);
    compactOption.resize(700, compactOption.heightForWidth(700));
    compactOption.show();
    app.processEvents();
    require(compactOption.heightForWidth(700) == kobalt::ui::metrics::control::stepSize,
            "Caption-only checkbox retained description spacing");
    const QPointF checkboxPoint(compactOption.width() - 8, compactOption.height() / 2);
    QMouseEvent checkboxDown(QEvent::MouseButtonPress, checkboxPoint, checkboxPoint, Qt::LeftButton,
                             Qt::LeftButton, Qt::NoModifier);
    QMouseEvent checkboxUp(QEvent::MouseButtonRelease, checkboxPoint, checkboxPoint, Qt::LeftButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&compactOption, &checkboxDown);
    QApplication::sendEvent(&compactOption, &checkboxUp);
    require(compactOption.isChecked(), "Checkbox rejected a tap in the empty part of its row");
    optionsHost.hide();
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            for (bool dark : { false, true }) {
                QWidget host;
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                QPalette palette = host.palette();
                palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                host.setPalette(palette);
                host.resize(px(900), px(700));
                host.show();
                PaintCountingOption option("A setting",
                                           "A description that wraps at narrow widths.", &host);
                int clicks = 0, toggles = 0;
                QObject::connect(&option, &QCheckBox::clicked, &host, [&] { ++clicks; });
                QObject::connect(&option, &QCheckBox::toggled, &host, [&] { ++toggles; });
                require(option.presentation().indicator == DescribedOption::Indicator::Toggle
                                && option.presentation().minimumRowHeight
                                        == int(metrics::settings::optionHeight)
                                && option.presentation().labelPixels == int(metrics::text::body)
                                && option.presentation().indicatorSize
                                        == QSize(metrics::settings::toggleWidth,
                                                 metrics::settings::toggleHeight),
                        "Option defaults changed with density");
                QImage previous;
                for (auto indicator :
                     { DescribedOption::Indicator::Toggle, DescribedOption::Indicator::Square,
                       DescribedOption::Indicator::Radio }) {
                    auto presentation = option.presentation();
                    presentation.indicator = indicator;
                    presentation.dividers = Edges(Qt::TopEdge) | Qt::BottomEdge;
                    presentation.horizontalInset = metrics::chrome::inset;
                    presentation.minimumRowHeight = metrics::chrome::optionHeight;
                    presentation.labelPixels = metrics::chrome::labelText;
                    presentation.descriptionPixels = metrics::chrome::descriptionText;
                    presentation.indicatorSize = indicator == DescribedOption::Indicator::Toggle
                            ? QSize(metrics::settings::toggleWidth, metrics::settings::toggleHeight)
                            : QSize(metrics::chrome::checkSize, metrics::chrome::checkSize);
                    const int beforeClicks = clicks, beforeToggles = toggles;
                    const bool beforeChecked = option.isChecked();
                    option.setPresentation(presentation);
                    require(clicks == beforeClicks && toggles == beforeToggles
                                    && option.isChecked() == beforeChecked,
                            "Option presentation emitted intent or changed selection");
                    option.resize(px(700), option.heightForWidth(px(700)));
                    option.show();
                    app.processEvents();
                    const auto unchecked = option.grab().toImage();
                    require(QColor::fromRgba(unchecked.pixel(0, 0)) == dividerColor(&option)
                                    && QColor::fromRgba(unchecked.pixel(0, unchecked.height() - 1))
                                            == dividerColor(&option),
                            "Option lost configured divider edges");
                    if (!previous.isNull())
                        require(previous != unchecked, "Option indicators paint the same shape");
                    previous = unchecked;
                    // Drain queued exposure paints before measuring setter work.
                    bool settled = false;
                    for (int attempt = 0; attempt < 8 && !settled; ++attempt) {
                        const int pendingPaints = option.paints;
                        app.processEvents();
                        settled = option.paints == pendingPaints;
                    }
                    require(settled, "Option exposure paints did not settle");
                    const int paints = option.paints;
                    option.setPresentation(presentation);
                    app.processEvents();
                    require(option.paints == paints, "Unchanged option presentation repainted");
                    const QPointF point(px(20), option.height() / 2);
                    QMouseEvent down(QEvent::MouseButtonPress, point, point, Qt::LeftButton,
                                     Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent up(QEvent::MouseButtonRelease, point, point, Qt::LeftButton,
                                   Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(&option, &down);
                    QApplication::sendEvent(&option, &up);
                    require(clicks == beforeClicks + 1 && toggles == beforeToggles + 1
                                    && option.isChecked(),
                            "Option indicator rejected row input or changed native signal timing");
                    require(option.grab().toImage() != unchecked,
                            "Checked option indicator did not change");
                    option.setEnabled(false);
                    QApplication::sendEvent(&option, &down);
                    QApplication::sendEvent(&option, &up);
                    require(clicks == beforeClicks + 1 && option.isChecked(),
                            "Disabled option accepted row input");
                    option.setEnabled(true);
                    option.setChecked(false);
                    app.processEvents();
                }
                DescribedOption compact("Compact", {}, &host);
                require(compact.heightForWidth(px(700)) == int(metrics::control::stepSize),
                        "Compact option default height changed");
                auto compactPresentation = compact.presentation();
                compactPresentation.indicator = DescribedOption::Indicator::Radio;
                compactPresentation.minimumRowHeight = px(150);
                compact.setPresentation(compactPresentation);
                require(compact.minimumHeight() == px(150),
                        "Option configuration lost caller minimum height");
                require(compact.heightForWidth(px(700))
                                == qMax(px(150), int(metrics::control::stepSize)),
                        "Compact option ignored the configured minimum height");
            }
        }
        setDensity(savedDensity);
    }

    kobalt::ui::WholeLineLabel excerpt;
    excerpt.setFont(kobalt::ui::interfaceFont());
    {
        auto font = excerpt.font();
        font.setPixelSize(30);
        excerpt.setFont(font);
        auto colors = excerpt.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        excerpt.setPalette(colors);
        excerpt.setAutoFillBackground(true);
    }
    excerpt.resize(400, 106);
    excerpt.setText("<b>MMMM</b><br>MMMM<br>MMMM<br>MMMM");
    excerpt.show();
    app.processEvents();
    const auto excerptImage = excerpt.grab().toImage();
    int excerptInkRows = 0, excerptLines = 0;
    for (int y = 0; y < excerptImage.height(); ++y) {
        bool ink = false;
        for (int x = 0; x < excerptImage.width(); ++x)
            ink |= qGray(excerptImage.pixel(x, y)) < 128;
        if (ink)
            ++excerptInkRows;
        else if (excerptInkRows) {
            require(excerptInkRows >= 20, "Search excerpt clips a text line");
            ++excerptLines;
            excerptInkRows = 0;
        }
    }
    require(excerptLines > 0 && excerptLines < 4 && excerptInkRows == 0,
            "Search excerpt does not end between complete lines");
    excerpt.hide();
    for (int ppi : { 167, 212, 300 }) {
        kobalt::ui::setDensity(ppi);
        QWidget host;
        kobalt::ui::styleRoot(&host);
        kobalt::ui::PopupCard card(&host);
        auto *title = card.title("Use this font for new books?", "popupTitle");
        auto *message = card.message("Your current book keeps its own appearance settings.",
                                     "popupMessage");
        auto *actions = card.actions();
        auto *cancel = kobalt::ui::makeButton(&card, actions, "popupCancel", "Cancel", [] { });
        auto *confirm =
                kobalt::ui::makeButton(&card, actions, "popupConfirm", "Make default", [] { });
        card.fitToWidth(kobalt::ui::metrics::notice::cardWidth);
        card.show();
        host.show();
        app.processEvents();
        const int textPixels = kobalt::ui::metrics::chrome::labelText;
        require(title->font().pixelSize() == textPixels && title->font().bold(),
                "Popup title lost its shared typography");
        require(message->font().pixelSize() == textPixels && !message->font().bold(),
                "Popup body lost its shared typography");
        require(cancel->font().pixelSize() == textPixels
                        && confirm->font().pixelSize() == textPixels,
                "Popup actions inherited a different text size");
        require(cancel->height() == confirm->height(), "Popup actions have different heights");
        require(confirm->x() - cancel->geometry().right() - 1
                        == int(kobalt::ui::metrics::notice::cardGap),
                "Popup actions lost their shared gap");
        require(card.rect().contains(title->geometry()) && card.rect().contains(message->geometry())
                        && card.rect().contains(cancel->geometry())
                        && card.rect().contains(confirm->geometry()),
                "Popup content exceeds the card at this density");
        require(message->height() >= message->heightForWidth(message->width()),
                "Popup body clips wrapped text");
        host.hide();
    }
    kobalt::ui::setDensity(kobalt::ui::designPpi);
    const auto originalPalette = app.palette();
    for (const bool dark : { false, true }) {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        QPalette colors = originalPalette;
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        host.setPalette(colors);
        kobalt::ui::styleRoot(&host);
        QLabel passage("Reading page", &host);
        passage.setGeometry(20, 20, 400, 80);
        kobalt::ui::Button outside("Underlying control", &host);
        outside.setGeometry(20, 680, 400, 80);
        QLabel colorPatch(&host);
        colorPatch.setGeometry(450, 20, 100, 80);
        colorPatch.setStyleSheet("background:#347abd;");
        // Qt5 draws a dotted focus outline on the first child button. Keep
        // focus on the host so the backdrop check compares the same state.
        host.setFocusPolicy(Qt::StrongFocus);
        host.show();
        host.setFocus();
        app.processEvents();
        const auto page = host.grab().toImage();
        kobalt::ui::ModalOverlay overlay(&host);
        overlay.setGeometry(host.rect());
        auto *card = overlay.card();
        auto *rows = card->rows();
        auto *label = new QLabel("Synced progress", card);
        rows->addWidget(label);
        auto *keep = new kobalt::ui::Button("Keep reading here", card);
        rows->addWidget(keep);
        auto *go = new kobalt::ui::Button("Go to synced position", card);
        rows->addWidget(go);
        card->setFixedSize(450, 320);
        overlay.centerCard();
        overlay.show();
        overlay.setFocus();
        app.processEvents();
        require(!overlay.isWindow() && overlay.window() == &host,
                "Progress overlay has a separate backing store/theme");
        const auto shown = host.grab().toImage();
        const auto paper = dark ? QColor(Qt::black) : QColor(Qt::white);
        const QPoint gutter = card->pos() + QPoint(4, 4);
        require(QColor::fromRgba(shown.pixel(gutter)) == paper,
                "Progress card gutter has the wrong theme");
        for (int y = 0; y < page.height(); ++y)
            for (int x = 0; x < page.width(); ++x)
                if (!card->geometry().contains(x, y))
                    require(shown.pixel(x, y) == page.pixel(x, y),
                            "Modal changed pixels outside its card");
        overlay.setDimmed(true);
        const auto patterned = host.grab().toImage();
        int stripedPixels = 0, paperPixels = 0;
        for (int y = 110; y < 180; ++y) {
            for (int x = 0; x < 60; ++x) {
                const auto value = QColor::fromRgba(patterned.pixel(x, y));
                stripedPixels += value != paper;
                paperPixels += value == paper;
            }
        }
        require(stripedPixels > 0 && paperPixels > 0,
                "Modal backdrop is missing its diagonal pattern");
        require(patterned.pixel(500, 50) != page.pixel(500, 50),
                "Modal backdrop did not fade background content");
        for (int y = card->y(); y < card->geometry().bottom(); ++y)
            for (int x = card->x(); x < card->geometry().right(); ++x)
                require(patterned.pixel(x, y) == shown.pixel(x, y),
                        "Modal pattern changed the foreground card");
        overlay.setInputBarrier(false);
        const auto nonblocking = host.grab().toImage();
        require(nonblocking.pixel(500, 50) == page.pixel(500, 50),
                "A nonblocking modal painted a backdrop");
        overlay.setInputBarrier(true);
        overlay.setDimmed(false);
        for (int n = 0; n < 6; ++n) {
            QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
            QApplication::sendEvent(host.focusWidget(), &tab);
            require(overlay.isAncestorOf(host.focusWidget()),
                    "Modal keyboard focus escaped to underlying controls");
        }
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&overlay, &escape);
        require(overlay.isVisible(), "Escape silently dismissed a progress choice");
        host.resize(800, 600);
        app.processEvents();
        require(card->geometry().center() == overlay.rect().center(),
                "Modal card did not follow reader geometry");
        host.resize(600, 800);
        overlay.hide();
        host.setFocus();
        app.processEvents();
        require(host.grab().toImage() == page,
                "Dismissed backdrop did not restore the page exactly");
        kobalt::ui::PopupWindow opening(&host, dark);
        opening.setGeometry(host.geometry());
        auto *openingCard = opening.card();
        openingCard->message("Loading book…");
        auto *bar = new kobalt::ui::ProgressBar(openingCard);
        bar->setValue(50);
        openingCard->rows()->addWidget(bar);
        openingCard->fitToWidth(450);
        opening.show();
        app.processEvents();
        auto image = opening.grab().toImage();
        require(openingCard->geometry().center() == opening.rect().center(),
                "Opening card is not centered");
        require(QColor::fromRgba(image.pixel(openingCard->pos() + QPoint(4, 4))) == paper,
                "Opening popup did not use the shared theme");
        for (int y = 0; y < page.height(); ++y)
            for (int x = 0; x < page.width(); ++x)
                if (!openingCard->geometry().contains(x, y))
                    require(image.pixel(x, y) == page.pixel(x, y),
                            "Opening popup changed its captured background");
        opening.hide();
        app.processEvents();
        require(host.grab().toImage() == page, "Closing the opening popup damaged its parent");
        host.hide();
    }
    {
        using namespace kobalt::ui;
        // A selected folder can replace a same-path face between book openings.
        for (bool loaded : { false, true }) {
            QTemporaryDir folder;
            require(folder.isValid(), "Cannot create font refresh fixture");
            const auto path = folder.path() + "/Reading.ttf";
            const auto regular = kobalt::test::readerAssets().fontData(
                    "ebook-supplemental/NV_Bitter-Regular.ttf");
            const auto bold =
                    kobalt::test::readerAssets().fontData("ebook-supplemental/NV_Bitter-Bold.ttf");
            require(!regular.isEmpty() && !bold.isEmpty() && regular != bold,
                    "Missing replacement font fixtures");
            const auto replace = [&path](const QByteArray &bytes) {
                QFile file(path);
                require(file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                                && file.write(bytes) == bytes.size(),
                        "Cannot replace font fixture");
            };
            replace(regular);
            const auto family = QString("Folder font refresh %1").arg(loaded);
            QFont changed(family);
            changed.setPixelSize(36);
            require(registerPrivateInterfaceFont(path, family), "Cannot register refresh fixture");
            QImage previous, tinted;
            if (loaded) {
                require(nativeEditorFontData(changed) == regular,
                        "Cannot load original font bytes");
                previous = renderPrivateText("iiiiWWWW", changed).image;
                tinted = tintedPrivateText(previous, Qt::gray);
            }
            replace(bold);
            forgetPrivateInterfaceFonts(folder.path());
            if (loaded)
                require(tintedPrivateText(previous, Qt::gray).constBits() != tinted.constBits(),
                        "Forgetting a font retained its tinted line");
            require(nativeEditorFontData(changed).isEmpty(),
                    "Removed font registration survived refresh");
            require(registerPrivateInterfaceFont(path, family)
                            && nativeEditorFontData(changed) == bold,
                    "Reopening retained stale font bytes or a stale lazy reader");
            if (loaded)
                require(renderPrivateText("iiiiWWWW", changed).image != previous,
                        "Font refresh retained cached glyphs or shaped text");
            forgetPrivateInterfaceFonts(folder.path());
        }
        // The imported folder can contain only a damaged font, with no registered faces.
        {
            QTemporaryDir folder;
            require(folder.isValid(), "Cannot create failed font fixture");
            const auto path = folder.filePath("Repaired.ttf");
            const auto family = QStringLiteral("Repaired folder font");
            QFile damaged(path);
            require(damaged.open(QIODevice::WriteOnly) && damaged.write("bad font", 8) == 8,
                    "Cannot create damaged font");
            damaged.close();
            require(!registerPrivateInterfaceFont(path, family), "Registered a damaged font");
            require(damaged.remove()
                            && QFile::copy(
                                    kobalt::test::readerAssets().file(
                                            "fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                                    path),
                    "Cannot install the repaired font");
            forgetPrivateInterfaceFonts(folder.filePath("other"));
            require(!registerPrivateInterfaceFont(path, family),
                    "An unrelated folder refresh retried a failed font");
            forgetPrivateInterfaceFonts(folder.path());
            require(registerPrivateInterfaceFont(path, family)
                            && !nativeEditorFontData(QFont(family)).isEmpty(),
                    "The refreshed folder did not register its repaired font");
            forgetPrivateInterfaceFonts(folder.path());
        }
        const auto alias = QStringLiteral("Dictionary private-only canary");
        require(registerPrivateInterfaceFont(
                        kobalt::test::readerAssets().file("fonts/NotoSansMath-Regular.ttf"), alias),
                "Cannot retain the dictionary canary font");
        QFont font(alias);
        font.setPixelSize(36);
        QFile editorFace(kobalt::test::readerAssets().file("fonts/NotoSansMath-Regular.ttf"));
        require(editorFace.open(QIODevice::ReadOnly)
                        && nativeEditorFontData(font) == editorFace.readAll(),
                "A private TrueType face must remain available for a native editor");
        require(nativeEditorFontData(QFont("Unregistered editor family")).isEmpty(),
                "An unknown editor family must not silently load an unrelated font");
        require(registerPrivateInterfaceFont(
                        kobalt::test::readerAssets().file("fonts/NotoSansMath-Regular.ttf"), alias),
                "Preparing a native editor must not change private preview registration");
        require(nativeEditorFontData(font, QString::fromUtf8("A\xF4\x8F\xBF\xBF")).isEmpty(),
                "An uncovered word must not import the private face into Qt");
        const auto bytes = nativeEditorFontData(font);
        const auto nativeFamily = QRawFont(bytes, 36, QFont::PreferNoHinting).familyName();
        require(!nativeFamily.isEmpty(), "The editor fixture has no native font family");
        QFont editorFont(nativeFamily);
        editorFont.setPixelSize(36);
        require(QRawFont::fromFont(editorFont).familyName() != nativeFamily,
                "The private editor fixture was already registered with Qt");
        QLineEdit editor;
        prepareNativeEditor(&editor);
        editor.setFont(editorFont);
        editor.setText(QStringLiteral("Reading"));
        editor.grab();
        require(QRawFont::fromFont(editor.font()).familyName() == nativeFamily,
                "Showing a native editor must load its selected private face");
        require(!kobalt::ui::registerEditorFont(editorFont),
                "Reopening the editor must not register its face again");
        PagedText preview;
        preview.resize(500, 150);
        preview.setMargins({});
        preview.setTextFont(font);
        preview.setHtml("iiiiWWWW");
        preview.show();
        const auto actual = preview.grab().toImage().convertToFormat(QImage::Format_RGB32);
        QImage expected(actual.size(), QImage::Format_RGB32);
        expected.fill(preview.palette().color(QPalette::Window));
        const auto glyphs = renderPrivateText(
                "iiiiWWWW", font, -1, {}, {}, PrivateTextEmphasis::FontFace, Qt::LeftToRight,
                { { 0, 8, font, preview.palette().color(QPalette::WindowText) } });
        QPainter painter(&expected);
        painter.drawImage(QPoint(0, glyphs.lineAscent) + glyphs.origin, glyphs.image);
        painter.end();
        const auto ink = [](const QImage &image) {
            QRect bounds;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qGray(image.pixel(x, y)) < 240)
                        bounds |= QRect(x, y, 1, 1);
            return bounds;
        };
        if (actual.copy(ink(actual)) != expected.copy(ink(expected))) {
            std::fprintf(stderr, "Canary actual ink %dx%d expected %dx%d font %s\n",
                         ink(actual).width(), ink(actual).height(), ink(expected).width(),
                         ink(expected).height(), qPrintable(preview.textFont().toString()));
        }
        require(!ink(expected).isEmpty()
                        && actual.copy(ink(actual)) == expected.copy(ink(expected)),
                "Dictionary definitions did not use the retained FreeType font glyphs");
    }
    kobalt::ui::PagedText definition;
    definition.resize(400, 95);
    definition.show();
    app.processEvents();
    QString paragraphs;
    for (int n = 0; n < 17; ++n)
        paragraphs += "<p style='margin:0;font-size:24px'>MMMM</p>";
    definition.setHtml(paragraphs);
    int completeLines = 0;
    for (int page = 0; page < definition.pages(); ++page) {
        definition.setPage(page);
        const QImage pixels = definition.grab().toImage();
        int inkRows = 0;
        for (int y = 0; y < pixels.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < pixels.width(); ++x)
                ink |= qGray(pixels.pixel(x, y)) < 128;
            if (ink)
                ++inkRows;
            else if (inkRows) {
                require(inkRows >= 15, "Definition page clipped part of a text line");
                ++completeLines;
                inkRows = 0;
            }
        }
        require(inkRows == 0, "Definition text reaches the bottom edge");
    }
    require(completeLines == 17, "Definition paging omitted or repeated a line");
    definition.resize(980, 426);
    QString table = "<table><tr><td>";
    for (int n = 0; n < 40; ++n)
        table += "<p style='margin:0;font-size:36px'>MMMM MMMM</p>";
    table += "</td><td>";
    for (int n = 0; n < 40; ++n)
        table += "<p style='margin:0;font-size:37px;color:#ff0000'>MMMM MMMM</p>";
    table += "</td></tr></table>";
    definition.setHtml(table);
    require(definition.pages() >= 5, "Multi-column definition was compressed into too few pages");
    for (bool secondColumn : { false, true }) {
        int tableLines = 0;
        for (int page = 0; page < definition.pages(); ++page) {
            definition.setPage(page);
            const auto pixels = definition.grab().toImage();
            int inkRows = 0;
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink = false;
                // Separate the columns by ink colour so either can wrap freely.
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto pixel = pixels.pixel(x, y);
                    ink |= secondColumn
                            ? qRed(pixel) > 160 && qGreen(pixel) < 80 && qBlue(pixel) < 80
                            : qRed(pixel) < 128 && qGreen(pixel) < 128 && qBlue(pixel) < 128;
                }
                if (ink)
                    ++inkRows;
                else if (inkRows) {
                    require(inkRows >= 23, "Definition page shrank or clipped its text");
                    ++tableLines;
                    inkRows = 0;
                }
            }
            require(inkRows == 0, "Definition column reaches the bottom edge");
        }
        require(tableLines == 40, "Table pagination omitted or repeated a line");
    }
    {
        QString uneven = "<table><tr><td>";
        for (int line = 0; line < 14; ++line)
            uneven += "<p style='margin:0;font-size:36px;color:#ff0000'>MMMM</p>";
        uneven += "</td><td><p style='margin:0;font-size:36px'>MMMM</p></td></tr>"
                  "<tr><td><p style='margin:0;font-size:36px;color:#00aa00'>MMMM</p></td>"
                  "<td><p style='margin:0;font-size:36px;color:#0000ff'>MMMM</p></td></tr></table>";
        definition.setHtml(uneven);
        int counts[4] = {}, firstRows[4] = { -1, -1, -1, -1 };
        for (int page = 0; page < definition.pages(); ++page) {
            definition.setPage(page);
            const auto pixels = definition.grab().toImage();
            int inkRows[4] = {};
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink[4] = {};
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto pixel = pixels.pixel(x, y);
                    ink[0] |= qRed(pixel) > 160 && qGreen(pixel) < 80 && qBlue(pixel) < 80;
                    ink[1] |= qRed(pixel) < 80 && qGreen(pixel) < 80 && qBlue(pixel) < 80;
                    ink[2] |= qRed(pixel) < 80 && qGreen(pixel) > 120 && qBlue(pixel) < 80;
                    ink[3] |= qRed(pixel) < 80 && qGreen(pixel) < 80 && qBlue(pixel) > 160;
                }
                for (int color = 0; color < 4; ++color) {
                    if (ink[color]) {
                        if (firstRows[color] < 0)
                            firstRows[color] = page * pixels.height() + y;
                        ++inkRows[color];
                    } else if (inkRows[color]) {
                        require(inkRows[color] >= 23, "Uneven table clipped a line");
                        ++counts[color];
                        inkRows[color] = 0;
                    }
                }
            }
            for (int color = 0; color < 4; ++color)
                require(inkRows[color] == 0, "Uneven table reaches the page edge");
        }
        require(counts[0] == 14 && counts[1] == 1 && counts[2] == 1 && counts[3] == 1,
                "Uneven table lost or repeated a line");
        require(firstRows[2] == firstRows[3],
                "A table cell acquired a page break from its neighbor");
        definition.setHtml(table);
    }
    const int portraitPages = definition.pages();
    definition.resize(1100, 600);
    app.processEvents();
    definition.resize(980, 426);
    app.processEvents();
    require(definition.pages() == portraitPages,
            "Resizing retained obsolete definition page breaks");
    {
        const QString list = "<ol style='margin:0;font-size:36px'>"
                             "<li style='margin:0'>MMMM</li><li style='margin:0'>MMMM</li>"
                             "<li style='margin:0 0 12px 0'>MMMM</li><li style='margin:0'>"
                + QString("MMMM ").repeated(32) + "</li><li style='margin:0'>MMMM</li></ol>";
        kobalt::ui::PagedDocument continuous;
        continuous.setDefaultFont(kobalt::ui::interfaceFont(36));
        continuous.setDocumentMargin(0);
        auto option = continuous.defaultTextOption();
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        continuous.setDefaultTextOption(option);
        continuous.setHtml(list);
        const int margin = kobalt::ui::metrics::acknowledgments::textMargin;
        const int width = 400;
        continuous.setTextWidth(width - 2 * margin);
        continuous.size();
        QVector<QTextBlock> items;
        for (auto block = continuous.begin(); block.isValid(); block = block.next())
            if (block.text().startsWith("MMMM"))
                items.append(block);
        require(items.size() == 5 && items[3].layout()->lineCount() > 1,
                "List fixture did not wrap its fourth item");
        const auto first = items[2].layout()->lineAt(0);
        const qreal firstBottom = items[2].layout()->position().y() + first.y() + first.height();
        const qreal secondTop =
                items[3].layout()->position().y() + items[3].layout()->lineAt(0).y();
        // Put the page boundary inside the margin, so neither adjacent line
        // crosses it. A later wrapped line must not jump back to that boundary.
        const int pageHeight = qRound((firstBottom + secondTop) / 2);
        require(firstBottom < pageHeight && pageHeight < secondTop,
                "List fixture lacks a margin-only page crossing");
        auto lines = [](const QImage &pixels) {
            int count = 0, inkRows = 0;
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink = false;
                for (int x = 0; x < pixels.width(); ++x)
                    ink |= qGray(pixels.pixel(x, y)) < 128;
                if (ink)
                    ++inkRows;
                else if (inkRows) {
                    require(inkRows >= 23 && inkRows <= 32,
                            "Wrapped list line was clipped or overlapped");
                    ++count;
                    inkRows = 0;
                }
            }
            require(inkRows == 0, "Wrapped list reaches the page edge");
            return count;
        };
        QImage reference(width, qCeil(continuous.size().height()) + 2 * margin,
                         QImage::Format_RGB32);
        reference.fill(Qt::white);
        {
            QPainter painter(&reference);
            painter.translate(margin, margin);
            QAbstractTextDocumentLayout::PaintContext context;
            context.palette = definition.palette();
            continuous.documentLayout()->draw(&painter, context);
        }
        const int expected = lines(reference);
        auto checkList = [&] {
            int count = 0;
            for (int page = 0; page < definition.pages(); ++page) {
                definition.setPage(page);
                count += lines(definition.grab().toImage());
            }
            require(count == expected,
                    "Margin-only page crossing lost or repeated wrapped list lines");
        };
        definition.resize(width, pageHeight + 2 * margin);
        app.processEvents();
        definition.setHtml(list);
        checkList();
        definition.resize(width, pageHeight + 2 * margin + 17);
        app.processEvents();
        checkList();
        definition.resize(width, pageHeight + 2 * margin);
        app.processEvents();
        checkList();
    }
    definition.hide();
    for (const bool dark : { false, true }) {
        for (const auto alignment : { Qt::AlignLeft, Qt::AlignHCenter }) {
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            kobalt::ui::styleRoot(&host);
            kobalt::ui::Button button("Get", &host);
            button.resize(220, 66);
            button.setPalette(kobalt::ui::readerPalette(button.palette(), dark));
            button.setContentAlignment(alignment);
            kobalt::ui::setLook(&button, kobalt::ui::looks::outlined().size(34).padded(0));
            QPixmap glyph(28, 28);
            glyph.fill(Qt::magenta);
            button.setIcon(QIcon(glyph));
            button.setIconSize(glyph.size());
            button.show();
            app.processEvents();
            const auto image = button.grab().toImage();
            QRect iconInk, textInk;
            for (int y = 4; y < image.height() - 4; ++y)
                for (int x = 4; x < image.width() - 4; ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (pixel == QColor(Qt::magenta))
                        iconInk |= QRect(x, y, 1, 1);
                    else if (dark ? qGray(pixel.rgb()) > 192 : qGray(pixel.rgb()) < 64)
                        textInk |= QRect(x, y, 1, 1);
                }
            if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE")) {
                const auto path = qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE");
                QDir().mkpath(path);
                image.save(path + QString("/button-%1-%2.png").arg(dark).arg(int(alignment)));
            }
            require(!iconInk.isEmpty() && !textInk.isEmpty()
                            && textInk.left() - iconInk.right() >= 8,
                    "Shared button icon and text overlap or lack a horizontal gap");
            require(qAbs(iconInk.center().y() - textInk.center().y()) <= 2
                            && qAbs(textInk.center().y() - button.rect().center().y()) <= 2,
                    "Shared button text and icon are not vertically centered");
            require(alignment == Qt::AlignLeft
                            ? qAbs(iconInk.left() - kobalt::ui::px(24)) <= 1
                            : qAbs((iconInk | textInk).center().x() - button.rect().center().x())
                                    <= 3,
                    "Shared button does not honor its horizontal content alignment");
        }
    }
    {
        QWidget owner;
        owner.resize(1100, 650);
        owner.show();
        kobalt::reader::DictionariesPage page(&owner);
        page.resize(owner.size());
        page.show();
        QVector<kobalt::DownloadDictionary> entries;
        for (const auto &id :
             { "en-fr", "ar-en", "en-en", "ar-ar", "de-de", "de-en", "el-el", "cs-cs" }) {
            kobalt::DownloadDictionary entry;
            entry.id = id;
            entry.language = entry.id.section('-', 0, 0);
            entry.target = entry.id.section('-', 1, 1);
            entry.name = entry.id;
            entry.size = 3500000;
            entries.append(entry);
        }
        page.setLanguage("en-US");
        page.setCatalog(entries);
        page.setState({ "en-en", "ar-ar" }, false, {});
        page.setStorage({ { "en-en", 92000000 }, { "ar-ar", 3500000 } }, 1000000000);
        app.processEvents();
        auto *first = page.findChild<QWidget *>("dictionaryRow0");
        require(first && first->property("dictionary_id").toString() == "en-en",
                "Book-language monolingual dictionary is not first");
        QSet<QString> seen;
        int actionWidth = -1, pageCount = 0;
        do {
            app.processEvents();
            ++pageCount;
            QVector<QWidget *> blocks;
            for (auto *child : page.findChildren<QWidget *>()) {
                if (!child->isVisible())
                    continue;
                if (child->objectName().startsWith("dictionaryRow")
                    || child->objectName().startsWith("dictionarySection")
                    || child->objectName().startsWith("dictionaryLanguage"))
                    blocks.append(child);
                if (child->objectName().startsWith("dictionaryAction")) {
                    if (actionWidth < 0)
                        actionWidth = child->width();
                    require(child->width() == actionWidth,
                            "Dictionary actions have different widths");
                }
            }
            std::sort(blocks.begin(), blocks.end(),
                      [](QWidget *left, QWidget *right) { return left->y() < right->y(); });
            require(!blocks.isEmpty()
                            && blocks.first()->objectName().startsWith("dictionarySection"),
                    "Continued dictionary page lacks a section caption");
            require(blocks.last()->objectName().startsWith("dictionaryRow"),
                    "Dictionary page ends with an orphan caption");
            for (auto *block : blocks)
                if (block->objectName().startsWith("dictionaryRow")) {
                    const auto id = block->property("dictionary_id").toString();
                    require(!seen.contains(id),
                            "Dictionary repeated between installed and available sections");
                    seen.insert(id);
                }
            auto *next = page.findChild<QPushButton *>("dictionariesNext");
            const auto fraction =
                    page.findChild<QLabel *>("dictionariesPage")->text().split(" of ");
            if (fraction.first() == fraction.last())
                break;
            next->click();
        } while (pageCount < 20);
        require(seen.size() == entries.size() && pageCount > 1, "Dictionary paging lost entries");
        auto *catalogCounter = page.findChild<QLabel *>("dictionariesPage");
        const auto finalCatalogPage = catalogCounter->text();
        page.findChild<QPushButton *>("dictionariesNext")->click();
        require(catalogCounter->text().startsWith("1 of "),
                "Dictionary list did not wrap forwards");
        page.findChild<QPushButton *>("dictionariesPrevious")->click();
        require(catalogCounter->text() == finalCatalogPage,
                "Dictionary list did not wrap backwards");
        page.setLanguage("zz");
        page.setState({}, false, {});
        app.processEvents();
        for (auto *label : page.findChildren<QLabel *>())
            if (label->isVisible())
                require(!label->text().contains("other languages")
                                && !label->text().contains("for this book"),
                        "Unknown language retains book-specific captions");
        auto resetPage = [&] {
            auto *previous = page.findChild<QPushButton *>("dictionariesPrevious");
            for (int turn = 0; turn < 20
                 && !page.findChild<QLabel *>("dictionariesPage")->text().startsWith("1 of ");
                 ++turn)
                previous->click();
            app.processEvents();
        };
        QVector<kobalt::DownloadDictionary> english;
        for (const auto &id : { "en-fr", "en-en", "en-de", "en-ar" }) {
            kobalt::DownloadDictionary entry;
            entry.id = id;
            entry.language = "en";
            entry.target = entry.id.section('-', 1, 1);
            entry.name = entry.id == "en-en" ? "English monolingual" : "English to " + entry.target;
            entry.license = "CC-BY-SA-4.0";
            entry.size = 3500000;
            english.append(entry);
        }
        page.resize(1100, 470);
        page.setLanguage("en");
        page.setCatalog(english);
        page.setState({}, false, {});
        resetPage();
        page.setState({}, false, {}, { "en-en" });
        require(!page.findChild<QPushButton *>("dictionaryAction0")->isEnabled()
                        && page.findChild<QPushButton *>("dictionaryAction1")->isEnabled(),
                "Only the dictionary being removed should disable Get");
        page.setState({}, false, {});
        require(page.findChild<QPushButton *>("dictionaryAction0")->isEnabled(),
                "Get stayed disabled after dictionary removal");
        QStringList ordered;
        do {
            for (int i = 0;
                 auto *row = page.findChild<QWidget *>(QString("dictionaryRow%1").arg(i)); ++i)
                ordered.append(row->property("dictionary_id").toString());
            auto *next = page.findChild<QPushButton *>("dictionariesNext");
            const auto fraction =
                    page.findChild<QLabel *>("dictionariesPage")->text().split(" of ");
            if (fraction.first() == fraction.last())
                break;
            next->click();
        } while (ordered.size() < 10);
        require(ordered == QStringList({ "en-en", "en-ar", "en-fr", "en-de" }),
                "Available dictionaries are not monolingual-first then target-language ordered");
        page.setLanguage("zz");
        resetPage();
        page.findChild<QPushButton *>("dictionariesNext")->click();
        app.processEvents();
        auto *continuedLanguage = dynamic_cast<kobalt::ui::ListHeader *>(
                page.findChild<QWidget *>("dictionaryLanguage0"));
        require(continuedLanguage && continuedLanguage->leftLabel()->text() == "English",
                "Language subcaption is not repeated on a continued page");
        page.setLanguage("en");
        resetPage();
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            page.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                             + "/downloads.png");
        int starts = 0, stops = 0;
        page.installRequested = [&](const QString &id) {
            ++starts;
            page.setTransfer({ id, 2000000, 3500000 });
            page.setState({}, true, {});
        };
        page.cancelRequested = [&] {
            ++stops;
            page.setTransfer({});
            page.setState({}, false, kobalt::DictionaryDownloadResult::Cancelled);
        };

        struct WifiAttempt : kobalt::SyncNetwork
        {
            bool connected() const override { return false; }

            void prepare(bool interactive, std::function<void(bool)> done) override
            {
                require(interactive, "Dictionary Wi-Fi needs an explicit user request");
                finish = std::move(done);
            }

            void cancel() override { finish = {}; }

            std::function<void(bool)> finish;
        };

        std::function<void(bool)> late;
        {
            kobalt::reader::DictionariesPage transient(&owner);
            transient.resize(owner.size());
            transient.show();
            transient.installRequested = [&](const QString &) { ++starts; };
            auto waiting = std::make_unique<WifiAttempt>();
            auto *network = waiting.get();
            transient.offerWifiDownload("en-en", std::move(waiting));
            auto *confirm = transient.findChild<QPushButton *>("dictionaryWifiConfirm");
            require(confirm, "Missing Wi-Fi action before settings teardown");
            confirm->click();
            late = std::move(network->finish);
        }
        require(bool(late), "Missing pending Wi-Fi completion");
        late(true);
        require(starts == 0, "A removed dictionary page started a late download");

        auto firstWifi = std::make_unique<WifiAttempt>();
        auto *firstAttempt = firstWifi.get();
        page.offerWifiDownload("en-fr", std::move(firstWifi));
        auto *stale = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryWifi"));
        require(stale, "Missing first Wi-Fi offer");
        auto *staleConfirm = stale->primaryButton();
        staleConfirm->click();
        const auto cancelled = firstAttempt->finish;
        require(bool(cancelled), "Missing first Wi-Fi completion");
        stale->secondaryButton()->click();

        auto wifi = std::make_unique<WifiAttempt>();
        auto *attempt = wifi.get();
        page.offerWifiDownload("en-en", std::move(wifi));
        auto *offer = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryWifi"));
        require(offer && !attempt->finish && starts == 0, "Offering Wi-Fi must not start it");
        // Deliver an old click even though the original button is now disabled.
        emit staleConfirm->clicked();
        require(!attempt->finish && offer->primaryButton()->isEnabled(),
                "A dismissed offer started the replacement Wi-Fi request");
        offer->primaryButton()->click();
        require(attempt->finish && !offer->primaryButton()->isEnabled(),
                "Wi-Fi preparation must wait before downloading");
        cancelled(true);
        require(offer->isVisible() && attempt->finish && starts == 0,
                "A cancelled Wi-Fi request affected the replacement offer");
        stale->secondaryButton()->click();
        require(offer->isVisible() && attempt->finish,
                "The old Cancel button stopped the replacement Wi-Fi request");
        stale->dismissed();
        require(offer->isVisible() && attempt->finish,
                "Dismissing the old offer stopped the replacement Wi-Fi request");
        auto finish = std::move(attempt->finish);
        finish(false);
        require(offer->primaryButton()->isEnabled() && starts == 0,
                "Failed Wi-Fi preparation must allow retry without downloading");
        offer->primaryButton()->click();
        offer->secondaryButton()->click();
        require(!attempt->finish && starts == 0, "Cancel must stop a pending Wi-Fi retry");
        QPointer<QPushButton> downloadAction = page.findChild<QPushButton *>("dictionaryAction0");
        downloadAction->click();
        auto *confirmation = dynamic_cast<kobalt::ui::ChoiceModal *>(
                owner.findChild<QWidget *>("dictionaryDownload"));
        app.processEvents();
        require(confirmation && confirmation->isVisible() && starts == 0,
                "Get must ask for confirmation before starting a download");
        require(confirmation->rect().contains(confirmation->card()->geometry()),
                "Download confirmation must fit a short settings viewport");
        require(confirmation->descriptionLabel()->text().contains("3.5 MB")
                        && confirmation->descriptionLabel()->text().contains("CC BY-SA 4.0"),
                "Download confirmation must show its actual size and license");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            owner.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/download-confirmation.png");
        confirmation->secondaryButton()->click();
        require(starts == 0 && !confirmation->isVisible(),
                "Cancel must dismiss confirmation without downloading");
        app.processEvents();
        downloadAction->click();
        owner.findChild<QPushButton *>("dictionaryDownloadConfirm")->click();
        require(starts == 1 && downloadAction
                        && downloadAction->text() == kobalt::strings::get("dictionaries.stop"),
                "Download action did not become Stop in place");
        downloadAction->click();
        require(stops == 1 && downloadAction && !downloadAction->icon().isNull(),
                "Cancelling did not restore the download icon and action in place");
        const auto failureShown = [&] {
            for (auto *label : page.findChildren<QLabel *>())
                if (label->isVisible()
                    && label->text() == kobalt::strings::get("dictionaries.download_failed"))
                    return true;
            return false;
        };
        require(!failureShown(), "A Stop request marked the download as failed");
        downloadAction->click();
        app.processEvents();
        owner.findChild<QPushButton *>("dictionaryDownloadConfirm")->click();
        require(starts == 2, "Reused dictionary action retained an outdated click handler");
        page.setState({}, true, {});
        page.setTransfer({ "en-en", 2000000, 3500000 });
        app.processEvents();
        auto *activeRow = page.findChild<QWidget *>("dictionaryRow0");
        auto *otherRow = page.findChild<QWidget *>("dictionaryRow1");
        require(otherRow, "Progress test needs a second dictionary row");
        PaintCountingObserver unrelatedPaints;
        otherRow->installEventFilter(&unrelatedPaints);
        for (auto *child : otherRow->findChildren<QWidget *>())
            child->installEventFilter(&unrelatedPaints);
        for (int received : { 2100000, 2200000, 2200000 }) {
            page.setStorage({}, 1000000000);
            page.setTransfer({ "en-en", received, 3500000 });
            page.setState({}, true, {});
            app.processEvents();
            require(page.findChild<QWidget *>("dictionaryRow0") == activeRow
                            && page.findChild<QWidget *>("dictionaryRow1") == otherRow,
                    "Download progress rebuilt dictionary rows");
        }
        require(unrelatedPaints.paints == 0,
                "Download progress repainted an unchanged dictionary row");
        auto *stopAction = page.findChild<QPushButton *>("dictionaryAction0");
        require(stopAction && !stopAction->icon().isNull()
                        && stopAction->iconSize().width() == kobalt::ui::px(28),
                "Transfer progress must use the Stop button's icon slot");
        require(page.findChild<QWidget *>("dictionaryRow0")->height()
                        == kobalt::ui::metrics::list::oneLine,
                "Downloading changed the dictionary row height");
        page.setTransfer({ "en-en", 3500000, 3500000 });
        const auto full = stopAction->icon().pixmap(stopAction->iconSize()).toImage();
        using Transfer = kobalt::DictionaryTransfer;
        for (auto phase : { Transfer::Extracting, Transfer::Indexing }) {
            page.setTransfer({ "en-en", 1, 4, phase });
            app.processEvents();
            const auto label = phase == Transfer::Extracting
                    ? kobalt::strings::get("dictionaries.extracting")
                    : kobalt::strings::get("dictionaries.indexing");
            require(page.findChild<QLabel *>("dictionarySize0")->text() == label,
                    "Installation still displays the completed download percentage");
            const auto partial = stopAction->icon().pixmap(stopAction->iconSize()).toImage();
            page.setTransfer({ "en-en", 3, 4, phase });
            require(stopAction->isEnabled() && partial != full
                            && stopAction->icon().pixmap(stopAction->iconSize()).toImage()
                                    != partial,
                    "Stop must show progress during extraction and indexing");
        }
        page.setTransfer({});
        page.setState({}, false, kobalt::DictionaryDownloadResult::Failed);
        app.processEvents();
        require(failureShown(), "Failed transfer lacks its row error");
        auto *retryAction = page.findChild<QPushButton *>("dictionaryAction0");
        require(retryAction && retryAction->toolTip().isEmpty()
                        && retryAction->accessibleDescription().isEmpty(),
                "Get retained the previous installation status");
        auto retryWifi = std::make_unique<WifiAttempt>();
        auto *retry = retryWifi.get();
        page.offerWifiDownload("en-en", std::move(retryWifi));
        owner.findChild<QPushButton *>("dictionaryWifiConfirm")->click();
        auto online = std::move(retry->finish);
        online(true);
        require(starts == 3 && !failureShown(), "A successful Wi-Fi retry must clear the failure");
        page.setTransfer({});
        page.setState({ "en-en" }, false, kobalt::DictionaryDownloadResult::Installed);
        require(!failureShown(), "An installed dictionary must not retain its Wi-Fi retry error");

        page.setState({}, false, {});
        page.installRequested = [](const QString &) { };
        page.findChild<QPushButton *>("dictionaryAction0")->click();
        app.processEvents();
        require(!failureShown(), "Next page action retained transfer failure");
        owner.findChild<QPushButton *>("dictionaryDownloadCancel")->click();
        app.processEvents();
        page.setState({ "en-en" }, false, {});
        resetPage();
        auto *installedHeader = dynamic_cast<kobalt::ui::ListHeader *>(
                page.findChild<QWidget *>("dictionarySection0"));
        require(installedHeader
                        && installedHeader->leftLabel()->text().startsWith(
                                "Installed for this book"),
                "Completed install did not move into the installed section");
        page.findChild<QPushButton *>("dictionariesPrevious")->click();
        page.setCatalog({ english[1] });
        page.setState({ "en-en" }, false, {});
        app.processEvents();
        require(!page.findChild<QPushButton *>("dictionariesPrevious")->isEnabled()
                        && !page.findChild<QPushButton *>("dictionariesNext")->isEnabled(),
                "Dictionary page did not clamp after the list shrank");
    }
    {
        const QString entry =
                "<a name='sample' /><b>sample</b> - noun</p><var><variant name='samples' /></var><p><ol><li>First meaning.</li><li>Second meaning.</li></ol></p></w>";
        QTextDocument document;
        document.setHtml(kobalt::DictionaryPanel::formatDefinition(entry.repeated(3)));
        int headings = 0;
        for (auto block = document.begin(); block.isValid(); block = block.next())
            if (block.text().startsWith("sample - noun")) {
                ++headings;
                require(!block.textList(),
                        "Later dictionary entry heading inherited a definition list");
            }
        require(headings == 3, "Dictionary formatting lost an entry heading");
        const QString ordinary = "<p>A regular definition.</p><ol><li>A meaning.</li></ol>";
        require(kobalt::DictionaryPanel::formatDefinition(ordinary) == ordinary,
                "Kobo normalization changed ordinary dictionary HTML");
    }
    {
        using kobalt::ReadingCard;
        require(ReadingCard::bodyLineHeight(100) == 0 && ReadingCard::bodyLineHeight(120) == 110
                        && ReadingCard::bodyLineHeight(140) == 120,
                "Default dictionary font changed its automatic leading");
        require(ReadingCard::bodyLineHeight(80, true) == 120
                        && ReadingCard::bodyLineHeight(100, true) == 120
                        && ReadingCard::bodyLineHeight(120, true) == 132
                        && ReadingCard::bodyLineHeight(140, true) == 144,
                "Custom dictionary font did not add twenty percent to its automatic leading");
    }
    {
        QWidget host;
        host.resize(800, 900);
        kobalt::ui::PagerBar outer(&host, "outer");
        QWidget nested(&host);
        nested.resize(600, 600);
        kobalt::ui::PagerBar inner(&nested, "inner");
        outer.setPage(0, 3, {}, true);
        inner.setPage(1, 2);
        int outerTurns = 0, innerTurns = 0;
        QObject::connect(outer.next, &QPushButton::clicked, [&] { ++outerTurns; });
        QObject::connect(inner.previous, &QPushButton::clicked, [&] { ++innerTurns; });
        host.show();
        app.processEvents();
        require(kobalt::ui::turnVisiblePageControl(&host, 1) && outerTurns == 0,
                "End of nested text paged the list behind it");
        require(kobalt::ui::turnVisiblePageControl(&host, -1) && innerTurns == 1,
                "Hardware paging missed the nested pager");
        nested.hide();
        require(kobalt::ui::turnVisiblePageControl(&host, 1) && outerTurns == 1,
                "Hidden nested pager intercepted a hardware turn");
    }
    {
        kobalt::library::Index index;
        for (int i = 0; i < 30; ++i)
            index.folders.append(
                    { QString("/books/folder-%1").arg(i), QString("Folder %1").arg(i) });
        for (int i = 0; i < 30; ++i) {
            kobalt::library::Book book;
            book.key = QString::number(i);
            book.title = QString("Book %1").arg(i);
            book.opened = 1;
            book.percent = 20;
            index.books.insert(book.key, book);
        }
        kobalt::library::LibraryView library(index, [](const QString &) { return QString(); });
        library.resize(1072, 1448);
        library.show();
        for (auto view : { kobalt::library::View::Home, kobalt::library::View::List,
                           kobalt::library::View::Grid }) {
            index.settings.view = view;
            library.refresh();
            app.processEvents();
            auto *counter = library.findChild<QLabel *>("libraryPage");
            require(counter && counter->isVisible(), "Multi-page Library view has no pager");
            const auto first = counter->text();
            library.pageButton(1);
            require(counter->text() != first, "Hardware buttons did not advance a Library view");
            library.pageButton(-1);
            require(counter->text() == first, "Hardware buttons did not return a Library view");
        }
        for (const QSize size : { QSize(1072, 1448), QSize(1448, 700) }) {
            library.resize(size);
            library.show();
            library.refresh();
            library.findChild<QPushButton *>("libraryMore")->click();
            library.findChild<QPushButton *>("libraryMoreFolders")->click();
            app.processEvents();
            auto *counter = library.findChild<QLabel *>("libraryFoldersPage");
            auto *folderPage = library.findChild<QWidget *>("libraryFolders");
            require(counter && counter->isVisible(), "Long folder list has no pager");
            const auto first = counter->text();
            QSet<QString> reached;
            int turns = 0;
            do {
                for (auto *widget : folderPage->findChildren<QWidget *>()) {
                    const auto name = widget->objectName();
                    if (!name.startsWith("libraryFolder") && name != "libraryCheckAtStart")
                        continue;
                    const auto center = widget->mapTo(&library, widget->rect().center());
                    auto *hit = library.childAt(center);
                    if (hit == widget || (hit && widget->isAncestorOf(hit)))
                        reached.insert(name);
                }
                library.pageButton(1);
                require(++turns < 100, "Folder paging did not wrap");
            } while (counter->text() != first);
            require(turns > 1, "Long folder list stayed on one page");
            for (int i = 0; i < index.folders.size(); ++i)
                require(reached.contains(QString("libraryFolder%1").arg(i)),
                        "Folder paging lost a row");
            require(reached.contains("libraryCheckAtStart") && reached.contains("libraryFoldersAdd")
                            && reached.contains("libraryFoldersRescan"),
                    "Folder paging lost the controls after the list");
            library.pageButton(-1);
            require(counter->text() != first, "Folder paging did not wrap backwards");
            library.pageButton(1);
            require(counter->text() == first, "Folder paging did not return to its first page");
            library.dismiss();
        }
    }
    QWidget reader;
    reader.resize(1072, 1448);
    reader.show();
    {
        kobalt::reader::SettingsPanel settings(&reader, {});
        settings.setGeometry(reader.rect());
        settings.show();
        auto *tab = settings.findChild<QPushButton *>("settingsDisplay");
        auto *title = settings.findChild<QLabel *>("settingsTitle");
        const auto label = kobalt::strings::get("settings.display");
        require(tab && title && tab->text() == label.toUpper() && !tab->icon().isNull(),
                "Display rail tab lost its uppercase label or icon");
        settings.fitContent({ kobalt::ui::px(720), reader.height() });
        require(tab->text() == label && title->text() == label && !tab->icon().isNull(),
                "Narrow settings lost the original section name or icon");
        settings.fitContent({ kobalt::ui::px(1440), reader.height() });
        require(tab->text() == label.toUpper() && !tab->icon().isNull(),
                "Restoring the rail lost the uppercase label or icon");
    }
    {
        kobalt::reader::SettingsPanel settings(&reader, {});
        settings.setGeometry(reader.rect());
        settings.show();
        app.processEvents();
        const auto sampleHeight = [&settings](const char *name) {
            auto *option = settings.sheet->findChild<QWidget *>(name);
            require(option && option->isVisible(), "Dictionary size preview is missing");
            const auto image = option->grab().toImage().convertToFormat(QImage::Format_RGB32);
            int first = image.height(), last = -1;
            for (int y = 4; y < image.height() - 4; ++y)
                for (int x = image.width() / 2; x < image.width() - 4; ++x)
                    if (qGray(image.pixel(x, y)) < 80) {
                        first = qMin(first, y);
                        last = qMax(last, y);
                    }
            return last >= first ? last - first + 1 : 0;
        };
        for (const auto &family :
             { kobalt::ui::interfaceFont().family(), kobalt::ui::brandFont(30).family() }) {
            settings.showDictionaryFontSizes(100, family, true, [](int) { });
            app.processEvents();
            const int small = sampleHeight("settingsDictionaryFontSize80");
            require(small > 0 && sampleHeight("settingsDictionaryFontSize140") > small,
                    "Dictionary size previews do not draw the selected text sizes");
            auto *option = settings.sheet->findChild<QWidget *>("settingsDictionaryFontSize140");
            auto *preview = option->findChild<QWidget *>("settingsDictionaryFontPreview140");
            require(preview && option->rect().contains(preview->geometry()),
                    "Extra large dictionary preview escapes its row");
            for (int percent : { 80, 100, 120, 140 }) {
                auto *choice = settings.sheet->findChild<QAbstractButton *>(
                        QString("settingsDictionaryFontSize%1").arg(percent));
                require(choice
                                && choice->text()
                                        == kobalt::reader::ThemingPage::dictionaryFontSizeLabel(
                                                percent),
                        "Standard interface text lost the dictionary size label");
                require(choice->accessibleName()
                                == kobalt::reader::ThemingPage::dictionaryFontSizeLabel(percent),
                        "Dictionary size choice lost its accessible name");
                auto *sample = settings.sheet->findChild<QWidget *>(
                        QString("settingsDictionaryFontPreview%1").arg(percent));
                auto *label = sample->findChild<QLabel *>();
                require(label, "Dictionary preview has no sample label");
                const int textWidth =
                        qCeil(QFontMetricsF(label->font()).horizontalAdvance(label->text()));
                require(label->width() >= textWidth, "Dictionary preview elides its sample text");
                const auto pixels = sample->grab().toImage().convertToFormat(QImage::Format_RGB32);
                QRect ink;
                for (int y = 0; y < pixels.height(); ++y)
                    for (int x = 0; x < pixels.width(); ++x)
                        if (qGray(pixels.pixel(x, y)) < 80)
                            ink |= QRect(x, y, 1, 1);
                require(!ink.isEmpty(), "Dictionary preview has no painted text");
                const auto bounds =
                        QRect(sample->mapTo(sample->parentWidget(), ink.topLeft()), ink.size());
                require(qAbs(bounds.top()
                             - (sample->parentWidget()->height() - bounds.bottom() - 1))
                                <= 2,
                        "Dictionary preview ink is not centered vertically in its row");
                require(ink.left() >= kobalt::ui::px(8) && ink.top() >= kobalt::ui::px(8)
                                && pixels.width() - ink.right() - 1 >= kobalt::ui::px(8)
                                && pixels.height() - ink.bottom() - 1 >= kobalt::ui::px(8),
                        "Dictionary preview ink has insufficient padding");
            }
            settings.dismissSheet();
        }
        const auto savedScale = kobalt::ui::textScale();
        const auto savedSize = reader.size();
        for (const auto &size : { QSize(1072, 1448), QSize(720, 1600), QSize(1600, 720) }) {
            reader.resize(size);
            const bool phone = size != QSize(1072, 1448);
            for (qreal scale : { 1.0, 1.25 }) {
                kobalt::ui::setLargeText(scale);
                settings.showDictionaryFontSizes(100, {}, false, [](int) { });
                app.processEvents();
                const QStringList shortNames{ "S", "M", "L", "XL" };
                int index = 0;
                for (int percent : { 80, 100, 120, 140 }) {
                    auto *choice = settings.sheet->findChild<QAbstractButton *>(
                            QString("settingsDictionaryFontSize%1").arg(percent));
                    const auto name = kobalt::reader::ThemingPage::dictionaryFontSizeLabel(percent);
                    const auto shown = phone ? shortNames[index] : name;
                    require(choice && choice->text() == shown,
                            "Dictionary size label does not match the screen and interface text size");
                    require(choice->accessibleName() == name,
                            "Dictionary size choice lost its full accessible name");
                    ++index;
                }
                settings.dismissSheet();
            }
        }
        reader.resize(savedSize);
        kobalt::ui::setLargeText(savedScale);
        int paragraphCommits = 0, chosenGap = -2, chosenIndent = -2;
        settings.showParagraphAdjustments(-1, 60, false, [&](int gap, int indent, bool) {
            ++paragraphCommits;
            chosenGap = gap;
            chosenIndent = indent;
        });
        app.processEvents();
        auto *indent = static_cast<kobalt::ui::SettingSlider *>(
                settings.sheet->findChild<QSlider *>("settingsParagraphIndentSlider"));
        auto *gap = static_cast<kobalt::ui::SettingSlider *>(
                settings.sheet->findChild<QSlider *>("settingsParagraphSpacingSlider"));
        require(indent && gap, "Paragraph adjustment sliders are missing");
        const int inset = kobalt::ui::metrics::control::sliderInset;
        const auto xAt = [inset](kobalt::ui::SettingSlider *control, double position) {
            return inset + qRound((control->width() - 2 * inset) * position);
        };
        const auto mouse = [](kobalt::ui::SettingSlider *control, QEvent::Type type, int x) {
            const QPointF local(x, control->height() / 2),
                    global = control->mapToGlobal(local.toPoint());
            QMouseEvent event(type, local, global,
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                              Qt::NoModifier);
            QApplication::sendEvent(control, &event);
        };
        const QVector<int> indentStops{ -1, 0, 25, 50, 75, 100, 125, 150, 175, 200, 300 };
        const QVector<double> indentPositions{ 0,     .25,  .3125, .375, .4375, .5,
                                               .5625, .625, .6875, .75,  1 };
        for (int i = 0; i < indentStops.size(); ++i) {
            const int before = paragraphCommits;
            indent->setValue(60);
            const int x = xAt(indent, indentPositions[i]);
            mouse(indent, QEvent::MouseButtonPress, x);
            require(indent->value() == indentStops[i] && paragraphCommits == before,
                    "Indent drag missed a hidden quarter stop or committed before release");
            mouse(indent, QEvent::MouseButtonRelease, x);
            require(paragraphCommits == before + 1 && chosenIndent == indentStops[i]
                            && chosenGap == -1,
                    "Indent release did not commit once with the unchanged Publisher gap");
        }
        // Sweep both ways to reject extra subdivisions, including above 200%.
        for (const bool reverse : { false, true }) {
            QVector<int> visited;
            const int before = paragraphCommits;
            const int span = indent->width() - 2 * inset;
            mouse(indent, QEvent::MouseButtonPress, reverse ? indent->width() : 0);
            for (int offset = 0; offset <= span; ++offset) {
                mouse(indent, QEvent::MouseMove, inset + (reverse ? span - offset : offset));
                if (visited.isEmpty() || visited.last() != indent->value())
                    visited.append(indent->value());
            }
            auto expected = indentStops;
            if (reverse)
                std::reverse(expected.begin(), expected.end());
            require(visited == expected && paragraphCommits == before,
                    "Indent drag added stops, skipped quarter stops or committed a draft");
            mouse(indent, QEvent::MouseButtonRelease, reverse ? 0 : indent->width());
        }
        for (const bool hide : { false, true }) {
            indent->setValue(60);
            const int before = paragraphCommits;
            mouse(indent, QEvent::MouseButtonPress, xAt(indent, .375));
            if (hide) {
                indent->hide();
                indent->show();
            } else {
                QEvent cancel(QEvent::TouchCancel);
                QApplication::sendEvent(indent, &cancel);
            }
            mouse(indent, QEvent::MouseButtonRelease, xAt(indent, .375));
            require(indent->value() == 60 && paragraphCommits == before,
                    "Abandoned indent drag lost its fine value or committed");
        }
        QPointingDevice touchDevice("indentation test", 1, QInputDevice::DeviceType::TouchScreen,
                                    QPointingDevice::PointerType::Finger,
                                    QInputDevice::Capability::Position, 2, 0);
        const auto touch = [&](kobalt::ui::SettingSlider *control, QEvent::Type type,
                               QPoint position, bool secondFinger = false) {
            const auto state = type == QEvent::TouchBegin ? QEventPoint::Pressed
                    : type == QEvent::TouchEnd            ? QEventPoint::Released
                                                          : QEventPoint::Updated;
            QEventPoint point(0, state, position, control->mapToGlobal(position));
            QMutableEventPoint::setPosition(point, position);
            QList<QEventPoint> points{ point };
            if (secondFinger)
                points.append(QEventPoint(1, QEventPoint::Pressed, position,
                                          control->mapToGlobal(position)));
            QTouchEvent event(type, &touchDevice, Qt::NoModifier, points);
            QApplication::sendEvent(control, &event);
        };
        for (int i = 0; i < indentStops.size(); ++i) {
            indent->setValue(60);
            const int before = paragraphCommits;
            const QPoint point(xAt(indent, indentPositions[i]), indent->height() / 2);
            touch(indent, QEvent::TouchBegin, point);
            require(indent->value() == indentStops[i] && paragraphCommits == before,
                    "Touch indent drag differs from mouse snapping");
            touch(indent, QEvent::TouchEnd, point);
            require(paragraphCommits == before + 1 && chosenIndent == indentStops[i],
                    "Touch indent release did not commit its stop once");
        }
        indent->setValue(60);
        const int beforeTouchCancel = paragraphCommits;
        const QPoint quarter(xAt(indent, .3125), indent->height() / 2);
        const QPoint half(xAt(indent, .375), indent->height() / 2);
        touch(indent, QEvent::TouchBegin, quarter);
        touch(indent, QEvent::TouchUpdate, half);
        require(indent->value() == 50 && paragraphCommits == beforeTouchCancel,
                "Touch movement did not reach a hidden stop without committing");
        QTouchEvent touchCancel(QEvent::TouchCancel, &touchDevice);
        QApplication::sendEvent(indent, &touchCancel);
        touch(indent, QEvent::TouchEnd, half);
        require(indent->value() == 60 && paragraphCommits == beforeTouchCancel,
                "Cancelled touch drag lost its fine value or committed");
        touch(indent, QEvent::TouchBegin, quarter);
        touch(indent, QEvent::TouchUpdate, half, true);
        touch(indent, QEvent::TouchEnd, half);
        require(indent->value() == 60 && paragraphCommits == beforeTouchCancel,
                "Multi-touch indent drag lost its fine value or committed");
        indent->setValue(60);
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentMore")->click();
        require(chosenIndent == 61, "Indent plus did not keep one-percent adjustment");
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentLess")->click();
        require(chosenIndent == 60, "Indent minus snapped instead of adjusting one percent");
        indent->setValue(0);
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentLess")->click();
        require(chosenIndent == -1, "Indent minus did not reach Publisher");
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentMore")->click();
        require(chosenIndent == 0, "Indent plus did not leave Publisher at zero");
        const QVector<int> gapStops{ -1, 0, 25, 50, 75, 100, 125, 150, 175, 200 };
        const QVector<double> gapPositions{ 0, .2, .3, .4, .5, .6, .7, .8, .9, 1 };
        for (int i = 0; i < gapStops.size(); ++i) {
            const QPoint point(xAt(gap, gapPositions[i]), gap->height() / 2);
            for (const bool useTouch : { false, true }) {
                gap->setValue(60);
                const int before = paragraphCommits;
                if (useTouch)
                    touch(gap, QEvent::TouchBegin, point);
                else
                    mouse(gap, QEvent::MouseButtonPress, point.x());
                require(gap->value() == gapStops[i] && paragraphCommits == before,
                        "Paragraph gap missed a quarter stop or committed before release");
                if (useTouch)
                    touch(gap, QEvent::TouchEnd, point);
                else
                    mouse(gap, QEvent::MouseButtonRelease, point.x());
                require(chosenGap == gapStops[i] && chosenIndent == 0
                                && paragraphCommits == before + 1,
                        "Paragraph gap release did not commit once with unchanged indentation");
            }
        }
        for (const bool reverse : { false, true }) {
            QVector<int> visited;
            const int before = paragraphCommits;
            const int span = gap->width() - 2 * inset;
            mouse(gap, QEvent::MouseButtonPress, reverse ? gap->width() : 0);
            for (int offset = 0; offset <= span; ++offset) {
                mouse(gap, QEvent::MouseMove, inset + (reverse ? span - offset : offset));
                if (visited.isEmpty() || visited.last() != gap->value())
                    visited.append(gap->value());
            }
            auto expected = gapStops;
            if (reverse)
                std::reverse(expected.begin(), expected.end());
            require(visited == expected && paragraphCommits == before,
                    "Paragraph gap drag skipped quarter stops or committed a draft");
            mouse(gap, QEvent::MouseButtonRelease, reverse ? 0 : gap->width());
        }
        gap->setValue(60);
        const int beforeGapCancel = paragraphCommits;
        const QPoint gapQuarter(xAt(gap, .3), gap->height() / 2);
        touch(gap, QEvent::TouchBegin, gapQuarter);
        QTouchEvent gapCancel(QEvent::TouchCancel, &touchDevice);
        QApplication::sendEvent(gap, &gapCancel);
        touch(gap, QEvent::TouchEnd, gapQuarter);
        require(gap->value() == 60 && paragraphCommits == beforeGapCancel,
                "Cancelled paragraph gap drag lost its fine value or committed");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingMore")->click();
        require(chosenGap == 61, "Paragraph gap plus did not keep one-percent adjustment");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingLess")->click();
        require(chosenGap == 60, "Paragraph gap minus snapped instead of adjusting one percent");
        gap->setValue(0);
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingLess")->click();
        require(chosenGap == -1, "Paragraph gap minus did not reach Publisher");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingMore")->click();
        require(chosenGap == 0, "Paragraph gap plus did not leave Publisher at zero");
        // Compare complete rail and label pixels with the original visible stops.
        for (auto *control : { indent, gap }) {
            for (const bool dark : { false, true }) {
                QPalette colors = control->palette();
                colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                control->setPalette(colors);
                control->setValue(60);
                const auto withStops = control->grab().toImage();
                kobalt::ui::SettingSlider original(nullptr, -1, control->maximum());
                const bool isIndent = control == indent;
                const QVector<int> visible = isIndent ? QVector<int>{ -1, 0, 100, 200, 300 }
                                                      : QVector<int>{ -1, 0, 50, 100, 150, 200 };
                const QStringList labels = isIndent
                        ? QStringList{ kobalt::strings::get("reader.publisher_spacing"), "0",
                                       "100%", "200%", "300%" }
                        : QStringList{ kobalt::strings::get("reader.publisher_spacing"),
                                       "0",
                                       "50%",
                                       "100%",
                                       "150%",
                                       "200%" };
                original.setMarkers(visible, kobalt::ui::SettingSlider::MarkerMode::Stops);
                original.setMarkerLabels(labels);
                original.setPalette(colors);
                original.resize(control->size());
                original.setValue(60);
                require(original.grab().toImage() == withStops,
                        "Paragraph slider differs from the original visible markers and labels");
                control->setAdditionalStops({});
                require(control->grab().toImage() == withStops,
                        "Hidden paragraph stops moved the handle, visible ticks or labels, or drew extra marks");
                control->setAdditionalStops(isIndent ? QVector<int>{ 25, 50, 75, 125, 150, 175 }
                                                     : QVector<int>{ 25, 75, 125, 175 });
                const int markerY = kobalt::ui::metrics::control::sliderLabelHeight
                        + kobalt::ui::metrics::control::sliderMarkerTop
                        + kobalt::ui::metrics::control::sliderMarkerHeight / 2;
                for (int i = 0; i < visible.size(); ++i)
                    require(qGray(withStops.pixel(xAt(control, double(i) / (visible.size() - 1)),
                                                  markerY))
                                    == (dark ? 255 : 0),
                            "Paragraph visible ticks no longer use the original equal spacing");
                for (double position :
                     (isIndent ? QVector<double>{ .3125, .375, .4375, .5625, .625, .6875 }
                               : QVector<double>{ .3, .5, .7, .9 }))
                    require(qGray(withStops.pixel(xAt(control, position), markerY))
                                    == (dark ? 0 : 255),
                            "Hidden paragraph stop drew a visible tick");
            }
        }
        settings.dismissSheet();
    }
    {
        kobalt::ui::PagedText text(&reader);
        text.resize(300, 260);
        text.setMargins({});
        text.setTextFont(kobalt::ui::interfaceFont(30));
        text.show();
        const auto lineGap = [&text] {
            const auto image = text.grab().toImage().convertToFormat(QImage::Format_RGB32);
            QVector<int> starts;
            bool previousInk = false;
            for (int y = 0; y < image.height(); ++y) {
                bool ink = false;
                for (int x = 0; x < image.width(); ++x)
                    ink |= qGray(image.pixel(x, y)) < 80;
                if (ink && !previousInk)
                    starts.append(y);
                previousInk = ink;
            }
            require(starts.size() == 3, "Dictionary line spacing clipped or overlapped a line");
            return starts[1] - starts[0];
        };
        text.setMinimumLineHeight(100);
        text.setHtml("<p style='line-height:8px'>Hg<br>Hg<br>Hg</p>");
        const int standard = lineGap();
        text.setMinimumLineHeight(120);
        require(lineGap() > standard, "Dictionary leading did not increase with the larger size");
        text.setHtml("<p style='line-height:150%'>Hg<br>Hg<br>Hg</p>");
        const int roomy = lineGap();
        text.setMinimumLineHeight(110);
        require(lineGap() == roomy, "Automatic dictionary leading reduced existing wider spacing");
        text.setHtml("<p style='line-height:100%'>Hg<br>Hg<br>Hg</p>");
        text.setMinimumLineHeight(120);
        text.setMinimumLineHeight(0);
        require(lineGap() == standard, "Restoring the dictionary size kept added line spacing");
        text.setMinimumLineHeight(120);
        const int beforeFontChange = lineGap();
        QEvent fontChange(QEvent::FontChange);
        QApplication::sendEvent(&text, &fontChange);
        require(lineGap() == beforeFontChange, "A font refresh discarded dictionary line spacing");
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        auto *definition = dynamic_cast<kobalt::ui::PagedText *>(
                panel.findChild<QWidget *>("dictionaryDefinition"));
        require(definition, "Dictionary definition widget is missing");
        const auto body = kobalt::ui::brandFont(30).family();
        const auto otherBody = kobalt::ui::chromeFont(30).family();
        const auto overrideFamily = kobalt::ui::interfaceFont(30).family();
        panel.setBookFont(body);
        panel.setDefinitionFont({}, 120);
        require(definition->textFont().family() == body,
                "Default dictionary font did not follow the book body");
        panel.setBookFont(otherBody);
        require(definition->textFont().family() == otherBody,
                "Default dictionary font did not follow a changed book font");
        panel.setDefinitionFont(overrideFamily, 140);
        const auto overrideSize = definition->textFont().pixelSize();
        panel.setBookFont(body);
        require(definition->textFont().family() == overrideFamily
                        && definition->textFont().pixelSize() == overrideSize,
                "Changing the book font replaced the explicit dictionary override");
        panel.setDefinitionFont({}, 140);
        require(definition->textFont().family() == body
                        && definition->textFont().pixelSize() == overrideSize,
                "Resetting the dictionary face did not restore the book font at the selected dictionary size");
    }
    for (const bool dark : { false, true }) {
        QWidget host;
        host.resize(600, 800);
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        host.setPalette(kobalt::ui::readerPalette(host.palette(), dark));
        host.show();
        kobalt::DictionaryPanel panel(&host);
        kobalt::DictionaryResult contrast;
        contrast.received = true;
        contrast.dictionary = "Contrast fixture";
        const QColor foreground = dark ? Qt::black : Qt::white;
        const QColor background = dark ? Qt::white : Qt::black;
        contrast.html = QString("<p><span style='color:%1;background-color:%2'>MMMM</span></p>")
                                .arg(foreground.name(), background.name());
        panel.open("word", contrast, QRect(10, 10, 40, 40));
        app.processEvents();
        auto *definition = panel.findChild<QWidget *>("dictionaryDefinition");
        require(definition && definition->isVisible(),
                "Contrast fixture did not open a dictionary definition");
        const auto image = definition->grab().toImage().convertToFormat(QImage::Format_RGB32);
        const auto capture = qEnvironmentVariable("KOBALT_RICH_TEXT_CAPTURE");
        if (!capture.isEmpty())
            require(image.save(capture
                               + QString("/dictionary-%1.png").arg(dark ? "dark" : "light")),
                    "Cannot save dictionary contrast capture");
        QRect backdrop;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) == background)
                    backdrop |= QRect(x, y, 1, 1);
        require(backdrop.width() > 30 && backdrop.height() > 20,
                "Dictionary definition lost its explicit background");
        int ink = 0;
        for (int y = backdrop.top(); y <= backdrop.bottom(); ++y)
            for (int x = backdrop.left(); x <= backdrop.right(); ++x)
                ink += image.pixelColor(x, y) == foreground;
        require(ink > 100, "Dictionary definition text is invisible against its background");
        contrast.dictionaryId = "downloaded:en-en";
        contrast.html = "<div><span style=\"color:#666666\">1.</span> Main text"
                        "<br/><i style=\"color:#666666\">Example sentence</i></div>";
        panel.open("word", contrast, QRect(10, 10, 40, 40));
        app.processEvents();
        const auto downloaded = definition->grab().toImage();
        const QColor secondary(dark ? "#bbbbbb" : "#444444");
        int secondaryPixels = 0;
        for (int y = 0; y < downloaded.height(); ++y)
            for (int x = 0; x < downloaded.width(); ++x)
                secondaryPixels += downloaded.pixelColor(x, y) == secondary;
        require(secondaryPixels > 20, "Downloaded examples must contrast with the paper");
    }
    {
        const QRect keyboard(0, 900, 1072, 548), key(927, 1235, 95, 95), query(0, 0, 595, 112);
        require(kobalt::keyboardEditDamage(QRegion(key) + query, keyboard, query)
                        && kobalt::keyboardEditDamage(key, keyboard, query)
                        && kobalt::keyboardEditDamage(query, keyboard, query),
                "Key and field edits must share one partial keyboard update");
        require(!kobalt::keyboardEditDamage(QRegion(key).united(query).boundingRect(), keyboard,
                                            query)
                        && !kobalt::keyboardEditDamage(keyboard, keyboard, query)
                        && !kobalt::keyboardEditDamage(key, {}, query)
                        && !kobalt::keyboardEditDamage(QRegion(key) + QRect(0, 400, 20, 20),
                                                       keyboard, query),
                "Keyboard opening and unrelated panel damage must keep the original refresh policy");
        constexpr quint64 modes = 2 | 4 | 8, ordinary = (quint64(1) << 38) | 8;
        {
            // Nickel's keyboard: the edited text refreshes in partial mode;
            // the key and a window-sized policy keep their own.
            const QRect field(190, 392, 692, 112), glyphs(220, 410, 120, 70),
                    screen(0, 0, 1072, 1448);
            QVector<QPair<QRect, quint64>> typed{
                { field, ordinary }, { glyphs, ordinary }, { key, ordinary }, { screen, ordinary }
            };
            kobalt::partialEditorPolicies(typed, field, modes, 4);
            require(typed[0].second == ((ordinary & ~modes) | 4)
                            && typed[1].second == ((ordinary & ~modes) | 4),
                    "Text typed with Nickel's keyboard must refresh in partial mode");
            require(typed[2].second == ordinary && typed[3].second == ordinary,
                    "Keys and window-sized policies must keep their own refresh mode");
            QVector<QPair<QRect, quint64>> unchanged{ { field, ordinary } };
            kobalt::partialEditorPolicies(unchanged, {}, modes, 4);
            require(unchanged[0].second == ordinary,
                    "Without Nickel's keyboard editor the field keeps its policy");
        }
        using kobalt::completeKeyboardWaveform;
        require(completeKeyboardWaveform(key, keyboard, 8, ordinary, modes) == ordinary,
                "A native mode-only key policy must receive the text waveform so field/key damage can split");
        require(completeKeyboardWaveform(key, keyboard, 4, ordinary, modes)
                        == ((ordinary & ~modes) | 4),
                "Completing a keyboard waveform must preserve partial update mode");
        require(completeKeyboardWaveform(query, keyboard, 8, ordinary, modes) == 8
                        && completeKeyboardWaveform(key, {}, 8, ordinary, modes) == 8
                        && completeKeyboardWaveform(QRect(0, 0, 1072, 1448), keyboard, 8, ordinary,
                                                    modes)
                                == 8,
                "Keyboard policy completion must not change header, hidden-keyboard or screen policies");
        require(completeKeyboardWaveform(key, keyboard, 0, ordinary, modes) == 0
                        && completeKeyboardWaveform(key, keyboard, 12, ordinary, modes) == 12
                        && completeKeyboardWaveform(key, keyboard, 0x48, ordinary, modes) == 0x48,
                "Explicit waveforms and invalid update modes must keep their original policy");
        QVector<QPair<QRect, quint64>> policies{ { keyboard, ordinary },
                                                 { keyboard, (ordinary & ~modes) | 2 } };
        const auto policy = [&](const auto &entries) {
            return kobalt::commonKeyboardPolicy(entries, modes, 8, 2);
        };
        require(policy(policies) == ordinary,
                "Mixed native keyboard modes lost the full update policy");
        std::reverse(policies.begin(), policies.end());
        require(policy(policies) == ordinary, "Keyboard cache policy depends on widget flag order");
        QImage pixels(1072, 1448, QImage::Format_ARGB32);
        pixels.fill(Qt::white);
        kobalt::KeyboardRefreshCache cache;
        require(!cache.unchanged(&pixels, keyboard, keyboard, ordinary, false)
                        && cache.unchanged(&pixels, key, keyboard, policy(policies), true),
                "Identical keyboard pixels with mixed native modes bypass the refresh cache");
        pixels.setPixelColor(key.center(), Qt::black);
        require(!cache.unchanged(&pixels, key, keyboard, policy(policies), true),
                "A changed keyboard key was incorrectly suppressed");
        const quint64 partial = (ordinary & ~modes) | 4;
        require(!cache.unchanged(&pixels, key, keyboard, partial, true)
                        && !cache.unchanged(&pixels, key, keyboard, ordinary, true),
                "A new full keyboard update was suppressed after a partial update");
        policies[0].second ^= quint64(1) << 39;
        require(policy(policies) == 0,
                "Different keyboard waveforms were combined for refresh suppression");
        policies = { { key, ordinary | 2 } };
        require(policy(policies) == 0, "An invalid keyboard mode was accepted by the pixel cache");
    }
    for (const bool dark : { false, true }) {
        const QColor paper(dark ? Qt::black : Qt::white), ink(dark ? Qt::white : Qt::black);
        for (const auto edge : { Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge }) {
            const bool horizontal = edge == Qt::TopEdge || edge == Qt::BottomEdge;
            for (const qreal scale : { .5, .558, .75, 1., 1.116, 1.25, 2. }) {
                for (const qreal offset : { 0., .2, .4, .6, .8 }) {
                    QImage image(QSize(qCeil(100 * scale) + 2, qCeil(100 * scale) + 2),
                                 QImage::Format_ARGB32_Premultiplied);
                    image.fill(paper);
                    {
                        QPainter painter(&image);
                        painter.translate(offset, offset);
                        painter.scale(scale, scale);
                        kobalt::ui::paintEdges(painter, QRect(0, 0, 100, 100), edge, ink, 3);
                        // An opaque child touches the inner border on half of the edge.
                        const QRect child = edge == Qt::TopEdge ? QRect(50, 3, 50, 97)
                                : edge == Qt::BottomEdge        ? QRect(50, 0, 50, 97)
                                : edge == Qt::LeftEdge          ? QRect(3, 50, 97, 50)
                                                                : QRect(0, 50, 97, 50);
                        painter.fillRect(child, paper);
                    }
                    const int exposed = qRound(offset + 25 * scale),
                              covered = qRound(offset + 75 * scale);
                    int visibleInk = 0;
                    for (int across = 0; across < image.width(); ++across) {
                        const auto bare = image.pixelColor(horizontal ? exposed : across,
                                                           horizontal ? across : exposed);
                        const auto adjacent = image.pixelColor(horizontal ? covered : across,
                                                               horizontal ? across : covered);
                        require(bare == adjacent,
                                "An opaque neighbor clips a scaled border differently from transparent content");
                        visibleInk += bare == ink;
                    }
                    require(visibleInk > 0, "Pixel alignment erased a scaled border");
                }
            }
        }
    }
    for (const bool lower : { false, true }) {
        class Keyboard final : public kobalt::KeyboardController
        {
        public:
            explicit Keyboard(QWidget *host) : host(host) { }

            bool active = false;

            bool show() override
            {
                active = true;
                kobalt::platform::setKeyboardBounds(
                        host->window(), QRect(0, host->height() - 300, host->width(), 300));
                return true;
            }

            void hide() override
            {
                active = false;
                kobalt::platform::setKeyboardBounds(host->window(), QRect());
            }

            void place() override { }

            QWidget *host;
        };

        Keyboard *keyboard = nullptr;
        kobalt::DictionaryPanel panel(&reader, [&](QWidget *host, QWidget *) {
            require(host == &reader,
                    "The keyboard must belong to the reader, separately from the dictionary sheet");
            auto value = std::make_unique<Keyboard>(host);
            keyboard = value.get();
            return value;
        });
        panel.setBookFont(kobalt::ui::brandFont(kobalt::ui::metrics::chrome::titleText).family());
        const QRect selection(20, lower ? 20 : reader.height() - 80, 50, 40);
        kobalt::DictionaryResult missing;
        missing.received = missing.restored = true;
        missing.dictionary = "Spanish";
        missing.dictionaryId = "es";
        if (!lower)
            missing.html = "<p>A matching definition.</p>";
        panel.open("hablaban", missing, selection);
        const auto original = panel.geometry();
        auto *edit = panel.findChild<QPushButton *>("dictionaryEdit");
        auto *query = panel.findChild<QLineEdit *>("dictionaryQuery");
        auto *cancel = panel.findChild<QPushButton *>("dictionaryClose");
        auto *submit = panel.findChild<QPushButton *>("dictionarySubmit");
        auto *definition = panel.findChild<QWidget *>("dictionaryDefinition");
        const auto editImage = edit->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        int editInk = 0;
        for (int y = 4; y < editImage.height() - 4; ++y)
            for (int x = 4; x < editImage.width() - 4; ++x)
                editInk += editImage.pixelColor(x, y) != edit->palette().color(QPalette::Window);
        require(editInk > 20, "The lookup edit button must paint its pencil icon");
        require(editImage.pixelColor(0, editImage.height() / 2).rgba()
                        == edit->palette().color(QPalette::Mid).rgba(),
                "The lookup edit cell needs a left divider");
        if (lower) {
            // Transparent text and opaque buttons must leave the same rule at
            // fractional preview positions, including Retina pixel scales.
            for (const qreal scale : { .33, .5, .558, .565, .75, 1., 1.116, 1.25, 2. }) {
                for (const qreal offset : { 0., .2, .4, .6, .8 }) {
                    QImage image(
                            QSize(qCeil(panel.width() * scale), qCeil(panel.height() * scale) + 1),
                            QImage::Format_ARGB32_Premultiplied);
                    image.fill(panel.palette().color(QPalette::Window));
                    {
                        QPainter painter(&image);
                        painter.translate(0, offset);
                        painter.scale(scale, scale);
                        panel.render(&painter);
                    }
                    const auto ink = panel.palette().color(QPalette::WindowText);
                    const auto rulePixels = [&](int x) {
                        int count = 0;
                        for (int y = 0;
                             y < qCeil(int(kobalt::ui::metrics::chrome::heavyRule) * scale) + 2;
                             ++y)
                            count += image.pixelColor(qRound(x * scale), y) == ink;
                        return count;
                    };
                    const int wordRule = rulePixels(int(kobalt::ui::metrics::chrome::inset) / 2);
                    require(wordRule > 0 && wordRule == rulePixels(edit->geometry().center().x())
                                    && wordRule == rulePixels(cancel->geometry().center().x()),
                            "Dictionary rule differs below transparent text and opaque buttons at a fractional pixel offset");
                }
            }
        }
        int requests = 0;
        QString requested;
        panel.requested = [&](const QString &value) {
            ++requests;
            requested = value;
        };
        edit->click();
        auto *heading = panel.findChild<QLabel *>("dictionaryWord");
        require(query->font().family() == heading->font().family()
                        && query->font().pixelSize() == heading->font().pixelSize(),
                "Editing the lookup must retain its heading font and size");
        require(query->isVisible() && keyboard->active && query->text() == "hablaban",
                "Lookup must remain editable with its current query, with or without a definition");
        require(panel.y() == 0 && panel.height() <= original.height() && definition->isVisible(),
                "Editing must move the compact dictionary sheet up and retain its definition");
        require(panel.geometry().bottom() < kobalt::platform::keyboardBounds(&reader).top(),
                "The dictionary sheet must not overlap its sibling keyboard");
        require(panel.findChild<QLabel *>("dictionaryEditHint")->isVisible(),
                "Editing must explain how to update the dictionary word");
        query->setText(" \n\t ");
        require(!submit->isEnabled(), "A blank lookup must not submit");
        keyboard->submitted();
        require(requests == 0 && query->isVisible(), "Keyboard submission must reject blank text");
        query->setText(QString::fromUtf8("  oír  "));
        keyboard->submitted();
        keyboard->submitted();
        require(requests == 1 && requested == QString::fromUtf8("oír") && !keyboard->active,
                "Keyboard submission must preserve accents, trim whitespace and run once");
        require(panel.geometry() == original && definition->isVisible() && !query->isVisible(),
                "Submission must restore the original dictionary sheet");
        require(panel.findChild<QPushButton *>("dictionarySelect")->accessibleDescription()
                        == "Spanish",
                "Editing must retain the selected dictionary");
        panel.open(requested, missing, selection);
        edit->click();
        require(query->text() == requested, "Reopening the editor must use the submitted lookup");
        query->setText("cancelled");
        cancel->click();
        require(requests == 1 && !keyboard->active && panel.geometry() == original,
                "Cancelling must retain the previous lookup without another request");
        edit->click();
        require(query->text() == requested, "Cancelled text must not replace the query");
        panel.hide();
        require(!keyboard->active && !query->hasFocus(),
                "Hiding lookup must dismiss its keyboard and focus");
        panel.open("another selection", missing, selection);
        edit->click();
        require(query->text() == "another selection",
                "A new selection must discard an unfinished edit");
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(query, &escape);
        require(!keyboard->active && !query->isVisible() && panel.isVisible(),
                "Escape must cancel the edit and retain the definition");
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        kobalt::DictionaryResult entry;
        entry.received = true;
        entry.dictionary = "English monolingual";
        entry.dictionaryId = "downloaded:en-en";
        entry.html = "<p>A surname from Cornwall.</p>";
        entry.source = QString::fromUtf8("WordNet 3.0 · English Wiktionary");
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        app.processEvents();
        auto *body = dynamic_cast<kobalt::ui::PagedText *>(
                panel.findChild<QWidget *>("dictionaryDefinition"));
        require(body->pages() == 1,
                "Compact dictionary sources must not add a page to a short definition");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            panel.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/source-footer.png");
        const auto before = body->grab().toImage();
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        require(body->grab().toImage() == before,
                "Unchanged dictionary source layout changed its pixels");
        reader.resize(720, 1448);
        panel.open("Trevelyan", entry, QRect(100, 100, 40, 40));
        require(body->pages() == 1, "Narrow source footer must remain compact");
        const auto capturePath = qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE");
        const auto *resize = panel.findChild<QWidget *>("dictionaryResize");
        for (const bool expanded : { false, true }) {
            reader.resize(expanded ? 1072 : 720, 1448);
            panel.setCardMode(expanded, expanded);
            const auto layout = expanded ? QStringLiteral("expanded") : QStringLiteral("narrow");
            const QRect anchor(100, 100, 40, 40);
            for (const bool downloaded : { false, true }) {
                entry.dictionaryId = downloaded ? "downloaded:en-en" : "native";
                entry.source = downloaded
                        ? QString::fromUtf8("WordNet 3.0 · English Wiktionary")
                        : QString::fromUtf8(
                                  "<p>© Sample Dictionary Press. All rights reserved.</p>");
                panel.open("Trevelyan", entry, anchor, false, 0, {}, reader.rect());
                require(resize && resize->isVisible() == expanded,
                        "Attribution fixture did not open in the expected dictionary layout");
                require(body->pages() == 1, "Short dictionary attribution must fit on one page");
                if (!capturePath.isEmpty())
                    panel.grab().save(capturePath + "/" + layout
                                      + (downloaded ? "-source.png" : "-copyright.png"));
            }
        }
        reader.resize(1072, 1448);
    }
    {
        kobalt::DictionaryPanel panel(&reader);
        QVector<kobalt::DictionaryChoice> choices{ { "en", "English" },
                                                   { "en-nl", "English to Dutch" } };
        panel.setChoices(choices);
        kobalt::DictionaryResult result;
        result.received = true;
        result.html = "<p>A definition.</p>";
        result.dictionary = "English to Dutch";
        panel.open("word", result, QRect(100, 100, 40, 40));
        auto *selector = panel.findChild<QPushButton *>("dictionarySelect");
        const int currentWidth = selector->width();
        const auto wordBounds = panel.findChild<QLabel *>("dictionaryWord")->geometry();
        require(currentWidth > int(kobalt::ui::metrics::chrome::cellWidth)
                        && selector->text().isEmpty(),
                "Dictionary selection must leave room for its icon and menu arrow");
        require(selector->accessibleDescription() == result.dictionary,
                "The current dictionary name must remain available to accessibility");
        choices.append({ "long", QString(100, 'W') });
        panel.setChoices(choices);
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth,
                "A different dictionary's long name must not widen the current selector");
        result.dictionary = "English";
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth
                        && panel.findChild<QLabel *>("dictionaryWord")->geometry() == wordBounds,
                "Changing dictionary names must not move or resize the lookup header");
        result.dictionary = "English monolingual";
        panel.open("word", result, QRect(100, 100, 40, 40));
        require(selector->width() == currentWidth
                        && selector->accessibleDescription() == result.dictionary,
                "A long dictionary name must retain the same icon cell and update accessibility");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            panel.grab().save(qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                              + "/icon-selector.png");
    }
    kobalt::DictionaryPanel dictionary(&reader);
    QVector<kobalt::DictionaryChoice> dictionaries;
    for (int i = 0; i < 31; ++i)
        dictionaries.append(
                { QString::number(i), QString("Dictionary %1").arg(i), i < 7 ? "en" : "es" });
    dictionary.setChoices(dictionaries);
    dictionary.setLanguage("en");
    kobalt::DictionaryResult result;
    result.dictionary = "Dictionary 8";
    result.dictionaryId = "8";
    result.received = true;
    result.html = QString("<p>A definition long enough to require several pages.</p>").repeated(50);
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072), QSize(720, 1448) }) {
        reader.resize(size);
        dictionary.open("word", result, QRect(100, 100, 40, 40));
        app.processEvents();
        auto *definition = dynamic_cast<kobalt::ui::PagedText *>(
                dictionary.findChild<QWidget *>("dictionaryDefinition"));
        auto *definitionPager =
                dictionary.findChild<QPushButton *>("dictionaryNext")->parentWidget();
        require(definitionPager && definitionPager->isVisible(), "Long definition lacks its pager");
        const int standardPages = definition->pages();
        dictionary.setDefinitionFont({}, 140);
        app.processEvents();
        require(definition->pages() > standardPages,
                "Larger dictionary text did not repaginate the definition");
        dictionary.setDefinitionFont("IBM Plex Mono", 120);
        require(definition->textFont().family() == "IBM Plex Mono"
                        && definition->textFont().pixelSize()
                                == qRound(int(kobalt::ui::metrics::chrome::labelText) * 1.2),
                "Dictionary font override was not applied to definition text");
        dictionary.setDefinitionFont({}, 100);
        app.processEvents();
        const QRect definitionGeometry = definition->geometry();
        const int definitionPages = definition->pages();
        dictionary.findChild<QPushButton *>("dictionarySelect")->click();
        app.processEvents();
        require(definition->geometry() == definitionGeometry
                        && definition->pages() == definitionPages,
                "Dictionary picker changed definition geometry or pagination");
        auto *choices = dictionary.findChild<QWidget *>("dictionaryChoices");
        auto *count = dictionary.findChild<QLabel *>("dictionaryChoicesPages");
        // A narrow sheet uses compact header cells.
        const int closeWidth = kobalt::isNarrowWidth(dictionary.width(), kobalt::ui::density())
                ? int(kobalt::ui::metrics::chrome::compactCellWidth)
                : int(kobalt::ui::metrics::chrome::cellWidth);
        require(dictionary.findChild<QPushButton *>("dictionaryClose")->size()
                        == QSize(closeWidth, kobalt::ui::metrics::chrome::actionHeight),
                "Dictionary close is not a full header cell");
        require(dictionary.x() == 0 && dictionary.width() == reader.width(),
                "Dictionary sheet does not span the screen");
        require(!definitionPager->isVisible(),
                "Definition pager remains visible under dictionary choices");
        require(count->isVisible() && count->text().contains(" of "),
                "Dictionary choices lack a page count");
        require(dictionary.rect().contains(choices->geometry()),
                "Dictionary choices exceed their panel");
        bool selected = false;
        for (auto *button : choices->findChildren<QPushButton *>()) {
            if (!button->isVisible())
                continue;
            require(choices->rect().contains(
                            QRect(button->mapTo(choices, QPoint()), button->size())),
                    "Dictionary choice or pager is clipped");
            if (button->objectName().startsWith("dictionaryChoice") && button->isCheckable())
                require(button->height() == kobalt::ui::metrics::lookup::choiceHeight,
                        "Dictionary choice row lost its compact height");
            selected |= button->isChecked() && button->text() == result.dictionary;
        }
        require(selected, "Dictionary picker did not open at the selected dictionary");
        if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE"))
            dictionary.grab().save(
                    qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE")
                    + QString("/chooser-%1-%2.png").arg(size.width()).arg(size.height()));

        QSet<QString> reached;
        const auto firstPage = count->text();
        int turns = 0, maximumChoices = 0;
        do {
            int visibleChoices = 0;
            QVector<QRect> cells;
            for (auto *button : choices->findChildren<QPushButton *>()) {
                if (!button->isVisible() || !button->objectName().startsWith("dictionaryChoice")
                    || !button->isCheckable())
                    continue;
                ++visibleChoices;
                require(!reached.contains(button->text()),
                        "Dense dictionary chooser repeats a dictionary across pages");
                reached.insert(button->text());
                for (const auto &cell : cells)
                    require(!cell.intersects(button->geometry()),
                            "Dense dictionary choices overlap");
                cells.append(button->geometry());
                if (size.width() >= kobalt::ui::px(900) && button->x() == 0) {
                    const auto image = button->grab().toImage();
                    require(image.pixelColor(image.width() - 1, image.height() / 2)
                                    == kobalt::ui::dividerColor(button),
                            "Dictionary columns lack their vertical separator");
                }
                require(choices->rect().contains(button->geometry()),
                        "Dense dictionary choice escapes the sheet");
            }
            maximumChoices = qMax(maximumChoices, visibleChoices);
            dictionary.findChild<QPushButton *>("dictionaryChoicesNext")->click();
            require(++turns < 40, "Dense dictionary chooser did not wrap");
        } while (count->text() != firstPage);
        require(reached.size() == dictionaries.size(),
                "Dense dictionary chooser lost installed dictionaries");
        if (size.width() >= kobalt::ui::px(900))
            require(maximumChoices >= 4,
                    "Two-column dictionary chooser did not increase visible options");

        dictionary.findChild<QPushButton *>("dictionarySelect")->click();
        app.processEvents();
        require(definitionPager->isVisible() && definition->geometry() == definitionGeometry
                        && definition->pages() == definitionPages,
                "Closing dictionary choices did not restore the definition pager without reflow");
    }
    // The header names the word before the dictionary, in the book face. A
    // word the face cannot draw in full is drawn in the interface sans. The
    // Latin-only title serif stands in for the book face here.
    {
        auto *word = dictionary.findChild<QLabel *>("dictionaryWord");
        auto *select = dictionary.findChild<QPushButton *>("dictionarySelect");
        const auto serif = kobalt::ui::brandFont(kobalt::ui::metrics::chrome::titleText).family();
        dictionary.setBookFont(serif);
        const auto familyFor = [&](const QString &text) {
            dictionary.open(text, result, QRect(100, 100, 40, 40));
            app.processEvents();
            word->ensurePolished();
            return word->font().family();
        };
        require(familyFor("sister") == serif && word->text() == "sister",
                "The dictionary header does not show the word in the book face");
        require(word->geometry().right() < select->x(),
                "The word overlaps the dictionary selector");
        require(familyFor(QString::fromUtf8("αδελφή")) != serif,
                "A Greek word used a Latin-only book face");
        require(familyFor(QString::fromUtf8("tiếng")) != serif,
                "A partly covered word mixed the book face with fallback glyphs");
        familyFor(QString(200, 'm'));
        require(word->text().endsWith(QString::fromUtf8("…"))
                        && word->geometry().right() < select->x(),
                "A long word was not cut before the selector");
    }
    reader.hide();
    kobalt::ui::Panel paper;
    paper.resize(200, 160);
    for (const auto color : { Qt::white, Qt::black }) {
        QPalette palette = paper.palette();
        palette.setColor(QPalette::Window, color);
        paper.setPalette(palette);
        QImage pixels(paper.size(), QImage::Format_RGB32);
        pixels.fill(Qt::red);
        // Opaque panels must fill their own pixels even when Qt does not
        // prepare a background. Include a partial repaint over old content.
        const QRect damage(20, 30, 100, 90);
        paper.render(&pixels, damage.topLeft(), QRegion(damage), QWidget::DrawChildren);
        require(QColor::fromRgb(pixels.pixel(damage.center())) == QColor(color),
                "Opaque panel left stale book pixels in its background");
        require(QColor::fromRgb(pixels.pixel(0, 0)) == QColor(Qt::red),
                "Panel painted outside its dirty region");
    }
    QWidget panel;
    new QVBoxLayout(&panel);
    panel.resize(1000, 120);
    panel.show();
    app.processEvents();
    kobalt::ui::SampleLabel sample(&panel);
    sample.optical = true;
    sample.setGeometry(0, 0, 400, 68);
    sample.show();
    {
        auto font = sample.font();
        font.setPixelSize(32);
        sample.setFont(font);
        auto colors = sample.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        sample.setPalette(colors);
        sample.setAutoFillBackground(true);
    }
    {
        sample.ensurePolished();
        const int wordWidth = sample.fontMetrics().boundingRect("Ancizar").width();
        sample.setGeometry(0, 0, wordWidth + 8, 64);
        sample.setAlignment(Qt::AlignCenter);
        sample.setText("Ancizar Serif");
        sample.setWordWrap(false);
        const auto singleLine = sample.grab().toImage();
        sample.setWordWrap(true);
        const auto wrapped = sample.grab().toImage();
        require(wrapped != singleLine, "A multiword font name still used a single elided line");
        int bands = 0;
        bool previous = false;
        for (int y = 0; y < wrapped.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < wrapped.width(); ++x)
                ink |= qGray(wrapped.pixel(x, y)) < 128;
            if (ink && !previous)
                ++bands;
            previous = ink;
        }
        require(bands == 2, "A multiword font name did not paint two complete lines");
        sample.setText(QString(60, 'M'));
        const auto longWord = sample.grab().toImage();
        sample.setWordWrap(false);
        require(sample.grab().toImage() == longWord,
                "An oversized single word wrapped instead of using an ellipsis");
        sample.setText("Libron");
        const auto shortName = sample.grab().toImage();
        sample.setWordWrap(true);
        require(sample.grab().toImage() == shortName,
                "Wrapping changed a short font name's appearance");
        sample.setWordWrap(false);
        sample.setGeometry(0, 0, 400, 68);
    }
    for (const auto *name : { "Libron", "Georgia", "gyp", "ÅÉê" }) {
        sample.setText(QString::fromUtf8(name));
        app.processEvents();
        const auto image = sample.grab().toImage();
        QRect ink;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qGray(image.pixel(x, y)) < 128)
                    ink = ink.united(QRect(x, y, 1, 1));
        require(!ink.isEmpty() && qAbs(ink.center().y() - sample.rect().center().y()) <= 2,
                "Font sample ink is not centered");
    }
    // The sample changes actual glyph ink, and Bionic modes suppress stored
    // overall weight. Leaving the mode restores the original sample pixels.
    sample.setText("Reading office");
    sample.setFont(kobalt::ui::fontSample("Libron"));
    const auto normalSample = sample.grab().toImage();
    auto inkAmount = [](const QImage &image) {
        double total = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                total += (255 - qGray(image.pixel(x, y))) / 255.0;
        return total;
    };
    sample.setAppearance({ 8, "off" });
    const auto heavierSample = sample.grab().toImage();
    require(inkAmount(heavierSample) > inkAmount(normalSample) * 1.08,
            "Weight did not thicken the font preview");
    for (const auto *mode : { "bold" }) {
        sample.setAppearance({ 0, mode });
        const auto emphasized = sample.grab().toImage();
        require(emphasized != normalSample && inkAmount(emphasized) > inkAmount(normalSample),
                "Bionic mode did not emphasize the font preview");
        sample.setAppearance({ 8, mode });
        require(sample.grab().toImage() == emphasized,
                "Bionic font preview stacked stored weight on its prefixes");
    }
    sample.setAppearance({ 0, "off" });
    require(sample.grab().toImage() == normalSample, "Font preview did not restore normal ink");
    const auto prefixes =
            kobalt::ui::samplePrefixes(QString::fromUtf8("Reading αλφα שלום a\xcc\x81"));
    require((prefixes == QVector<QPair<int, int>>{ { 0, 4 }, { 8, 2 }, { 13, 2 }, { 18, 2 } }),
            "Sample prefixes lost Unicode letters or combining marks");
    for (const auto *word :
         { u8"abⱠcd", u8"abᴫcd", u8"abꞳcd", u8"abᲀcd", u8"ＡＢＣＤＥ", u8"ab\U0001df00cd" }) {
        const auto text = QString::fromUtf8(word);
        const auto letter = text.toUcs4().at(2);
        // Qt5's Unicode tables predate some letters supported by the engine.
        if (!QChar::isLetter(letter))
            continue;
        const auto prefix = kobalt::ui::samplePrefixes(text);
        const int length = letter > 0xffff ? 4 : 3;
        require((prefix == QVector<QPair<int, int>>{ { 0, length } }),
                "An extended Latin or Cyrillic letter split a font-preview prefix");
    }
    require(kobalt::ui::samplePrefixes(QString::fromUtf8("العربية 中文 한국어")).isEmpty(),
            "Sample emphasis changed contextual or unsegmented scripts");
    require((kobalt::ui::samplePrefixes(QString::fromUtf8("rea\xc2\xad"
                                                          "d"))
             == QVector<QPair<int, int>>{ { 0, 2 } }),
            "Soft hyphen changed the sample prefix");
    sample.hide();
    kobalt::ui::Button action(&panel);
    action.setGeometry(0, 0, 92, 68);
    kobalt::ui::iconAction(&action, kobalt::ui::ControlIcon::Layout, "Page layout");
    action.show();
    app.processEvents();
    const auto idle = action.grab().toImage();
    action.setDown(true);
    const auto pressed = action.grab().toImage();
    require(idle != pressed, "Icon action has no pressed feedback");
    require(qGray(pressed.pixel(8, 8)) < 128, "Pressed icon action does not fill its background");
    action.setDown(false);
    action.hide();
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (const int ppi : { 167, 212, 300 })
            for (const bool dark : { false, true }) {
                setDensity(ppi);
                QWidget host;
                host.resize(px(200), px(140));
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                auto colors = originalPalette;
                const QColor ink = dark ? Qt::white : Qt::black,
                             paper = dark ? Qt::black : Qt::white;
                colors.setColor(QPalette::Window, paper);
                colors.setColor(QPalette::WindowText, ink);
                colors.setColor(QPalette::Mid, QColor("#999999"));
                colors.setColor(QPalette::Midlight, dark ? QColor("#333333") : QColor("#dddddd"));
                host.setPalette(colors);
                styleRoot(&host);
                host.show();
                PaintCountingButton button(&host);
                button.setGeometry(px(10), px(10), px(132), px(80));
                button.setCheckable(true);
                button.setIconSize(QSize(metrics::control::iconSize, metrics::control::iconSize));
                button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                int clicks = 0, toggles = 0;
                QObject::connect(&button, &QPushButton::clicked, &host, [&] { ++clicks; });
                QObject::connect(&button, &QPushButton::toggled, &host, [&] { ++toggles; });
                button.show();
                app.processEvents();
                const auto iconKey = button.icon().cacheKey();
                const auto geometry = button.geometry();
                for (const auto mode :
                     { ButtonPaintMode::Native, ButtonPaintMode::OutlinedAction,
                       ButtonPaintMode::ToolbarSquare, ButtonPaintMode::ToolbarCell }) {
                    button.setPaintMode(mode);
                    app.processEvents();
                    require(button.paintMode() == mode && button.icon().cacheKey() == iconKey
                                    && button.geometry() == geometry,
                            "Button paint mode changes its icon asset or geometry");
                    const int paints = button.paints;
                    button.setPaintMode(mode);
                    button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                    refreshButtonIcon(&button);
                    app.processEvents();
                    require(button.paints == paints && button.icon().cacheKey() == iconKey,
                            "Unchanged button configuration regenerates or repaints its icon");
                    require(clicks == 0 && toggles == 0,
                            "Programmatic button configuration emits user intent");
                }
                for (const bool enabled : { true, false })
                    for (const bool checked : { false, true })
                        for (const bool down : { false, true }) {
                            button.setEnabled(enabled);
                            button.setChecked(checked);
                            button.setDown(down);
                            const bool active = enabled && (checked || down);
                            button.setPaintMode(ButtonPaintMode::ToolbarSquare);
                            const auto square = button.grab().toImage();
                            button.setPaintMode(ButtonPaintMode::ToolbarCell);
                            const auto cell = button.grab().toImage();
                            const QPoint outer(px(2), button.height() / 2);
                            require(QColor::fromRgba(square.pixel(outer)) == paper
                                            && QColor::fromRgba(cell.pixel(outer))
                                                    == (active ? ink : paper),
                                    "Toolbar square and full-cell feedback have incorrect bounds");
                            require(active ? square != cell : square == cell,
                                    "Toolbar placement changes idle or disabled pixels, or loses active full-cell feedback");
                            button.setPaintMode(ButtonPaintMode::OutlinedAction);
                            const auto outlined = button.grab().toImage();
                            const QPoint interior(px(8), px(8));
                            require(QColor::fromRgba(outlined.pixel(interior))
                                            == (active ? ink : paper),
                                    "Outlined action background does not follow enabled, checked and pressed state");
                        }
                button.setEnabled(true);
                button.setChecked(false);
                button.setDown(false);
                button.setPaintMode(ButtonPaintMode::ToolbarCell);
                buttonIcon(&button, ControlIcon::Close);
                require(button.paintMode() == ButtonPaintMode::ToolbarCell
                                && button.iconConfiguration()->rendition
                                        == IconRendition::OriginalAsset,
                        "Original icon configuration changes the button painter");
                const auto originalClose =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                require(button.paintMode() == ButtonPaintMode::ToolbarCell
                                && button.icon().pixmap(metrics::control::iconCanvas,
                                                        metrics::control::iconCanvas)
                                                .toImage()
                                        != originalClose,
                        "Action rendition does not change the asset independently of the painter");
                button.setPaintMode(ButtonPaintMode::Native);
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::OriginalAsset, false });
                const auto plainRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::OriginalAsset, true });
                const auto sideRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                require(plainRotation != sideRotation,
                        "Original orientation icon ignores physical side buttons");
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::Action, false });
                const auto actionRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration({ ControlIcon::Portrait, IconRendition::Action, true });
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                == actionRotation,
                        "Action cropping changes its accepted standard orientation artwork");
                button.setIconConfiguration({ ControlIcon::Close });
                const auto beforeReplay =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                kobalt::ui::WidgetTheme::setDark(&host, !dark);
                refreshButtonIcon(&button);
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                != beforeReplay,
                        "Theme replay retains the previous icon ink");
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                refreshButtonIcon(&button);
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                == beforeReplay,
                        "Returning to a theme changes original icon geometry");
            }
        setDensity(savedDensity);
    }
    {
        using namespace kobalt::ui;
        QWidget host;
        WidgetTheme::setDark(&host, true);

        struct Frame : QWidget
        {
            using QWidget::QWidget;
            int changes = 0;

            bool event(QEvent *event) override
            {
                if (event->type() == QEvent::DynamicPropertyChange)
                    ++changes;
                return QWidget::event(event);
            }
        } frame(&host);

        QWidget child(&frame);
        require(!WidgetTheme::locallyDark(&frame) && themeColors(&child).paper == Qt::black,
                "A frame without a local theme did not inherit dark paper");
        const int before = frame.changes;
        WidgetTheme::setDark(&frame, false);
        WidgetTheme::setDark(&frame, false);
        require(frame.changes == before + 1 && themeColors(&child).paper == Qt::white,
                "An explicit light theme must override dark paper and notify once");
        WidgetTheme::set(&frame, WidgetTheme::Mode::Inherit);
        require(frame.changes == before + 2 && themeColors(&child).paper == Qt::black,
                "Clearing a local theme did not restore inherited dark paper");

        styleRoot(&host);
        QWidget sibling(&host);
        require(looked(&child), "Reader styling did not reach a nested control");
        WidgetTheme::useNativeColors(&frame);
        require(!looked(&frame) && !looked(&child) && looked(&sibling) && darkTheme(&child),
                "Native colors must exclude only the keyboard subtree from reader styling");
    }
    {
        QWidget host;
        host.setStyleSheet("*[reader_dark=true] QLabel { color: #234567; }");
        kobalt::ui::WidgetTheme::setDark(&host, true);
        QLabel label(&host);
        label.ensurePolished();
        require(label.palette().color(QPalette::WindowText) == QColor("#234567"),
                "The host style sheet no longer matches a dark reader");
    }
    kobalt::ui::WidgetTheme::setDark(&panel, true);
    {
        QWidget darkHost(&panel);
        kobalt::ui::styleRoot(&darkHost);
        kobalt::ui::Button darkAction(&darkHost);
        kobalt::ui::setLook(
                &darkAction,
                kobalt::ui::Look().inked(kobalt::ui::Tone::Ink).filled(kobalt::ui::Tone::Paper));
        kobalt::ui::restyle(&darkAction);
        // A button's fill is what its look paints, not a palette role.
        darkAction.resize(40, 40);
        const auto painted = darkAction.grab().toImage();
        require(darkAction.palette().color(QPalette::WindowText) == QColor(Qt::white)
                        && painted.pixelColor(painted.rect().center()) == QColor(Qt::black),
                "Dark component colors are wrong");
    }
    {
        QWidget nativeWindow;
        kobalt::ui::WidgetTheme::setDark(&nativeWindow, false);
        QWidget reader(&nativeWindow);
        kobalt::ui::WidgetTheme::setDark(&reader, true);
        kobalt::ui::Button nested("Read", &reader);
        nested.resize(180, 80);
        kobalt::ui::styleRoot(&reader);
        kobalt::ui::setLook(
                &nested,
                kobalt::ui::Look().inked(kobalt::ui::Tone::Ink).filled(kobalt::ui::Tone::Paper));
        kobalt::ui::restyle(&nested);
        require(nested.palette().color(QPalette::WindowText) == QColor(Qt::white),
                "Embedded reader uses the native window's light theme");
        require(kobalt::ui::noteColor(&nested) == kobalt::ui::themeColors(true).secondaryInk,
                "Embedded reader caption uses light-theme ink");
        const auto image = nested.grab().toImage();
        require(qGray(image.pixel(4, 4)) == 0,
                "Embedded reader button has white paper in dark mode");
        require(kobalt::ui::WidgetTheme::local(&nativeWindow)
                        == kobalt::ui::WidgetTheme::Mode::Light,
                "Reader changed its host window's theme");
    }
    require(app.palette() == originalPalette, "Component changed the native application's palette");
    PaintCountingButton button("Open panel", &panel);
    button.setGeometry(0, 0, 150, 60);
    button.show();
    app.processEvents();
    int paintsAtClick = -1;
    QObject::connect(&button, &QPushButton::clicked, &panel, [&] {
        paintsAtClick = button.paints;
        button.setText("Done");
    });
    auto sendMouse = [&](QEvent::Type type, QWidget *target) {
        const QPointF local(30, 30), global = target->mapToGlobal(local.toPoint());
        QMouseEvent event(type, local, global, Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };
    sendMouse(QEvent::MouseButtonPress, &button);
    app.processEvents();
    button.paints = 0;
    sendMouse(QEvent::MouseButtonRelease, &button);
    require(paintsAtClick == 0, "Button repainted released state before its click handler");
    app.processEvents();
    require(button.paints > 0, "Button lost its final repaint");
    for (auto indicator : { kobalt::ui::DescribedOption::Indicator::Toggle,
                            kobalt::ui::DescribedOption::Indicator::Square,
                            kobalt::ui::DescribedOption::Indicator::Radio }) {
        PaintCountingOption option("Refresh", "", &panel);
        auto presentation = option.presentation();
        presentation.indicator = indicator;
        option.setPresentation(presentation);
        option.setGeometry(0, 0, 260, 120);
        option.show();
        app.processEvents();
        int clicks = 0, paintsAtOptionClick = -1;
        QObject::connect(&option, &QCheckBox::clicked, &panel, [&] {
            ++clicks;
            paintsAtOptionClick = option.paints;
        });
        sendMouse(QEvent::MouseButtonPress, &option);
        app.processEvents();
        option.paints = 0;
        sendMouse(QEvent::MouseButtonRelease, &option);
        require(clicks == 1 && option.isChecked() && paintsAtOptionClick == 0,
                "Option paints synchronously before its click handler");
        app.processEvents();
        require(option.paints > 0, "Option loses its selected-state repaint");
        option.hide();
        PaintCountingPanel optionHost;
        optionHost.resize(300, 150);
        optionHost.show();
        auto *closingOption = new PaintCountingOption("Refresh", "", &optionHost);
        closingOption->setGeometry(10, 10, 260, 120);
        closingOption->show();
        QPointer<PaintCountingOption> optionGuard(closingOption);
        QObject::connect(closingOption, &QCheckBox::clicked, &optionHost,
                         [closingOption] { delete closingOption; });
        app.processEvents();
        sendMouse(QEvent::MouseButtonPress, closingOption);
        app.processEvents();
        optionHost.painted = QRegion();
        sendMouse(QEvent::MouseButtonRelease, closingOption);
        app.processEvents();
        require(!optionGuard && optionHost.painted.contains(QRect(10, 10, 260, 120)),
                "Closing option leaves its pressed background behind");
    }
    PaintCountingPanel destination;
    destination.resize(300, 150);
    destination.show();
    kobalt::ui::Button row("Read license", &destination);
    row.setGeometry(10, 10, 260, 80);
    row.show();
    QObject::connect(&row, &QPushButton::clicked, &destination, [&] { row.hide(); });
    app.processEvents();
    sendMouse(QEvent::MouseButtonPress, &row);
    app.processEvents();
    destination.painted = QRegion();
    sendMouse(QEvent::MouseButtonRelease, &row);
    app.processEvents();
    require(destination.painted.contains(row.geometry()),
            "Hidden pressed row leaves its background behind");
    destination.hide();
    auto *closing = new PaintCountingButton("Close", &panel);
    closing->setGeometry(0, 0, 150, 60);
    closing->show();
    QPointer<PaintCountingButton> guard(closing);
    QObject::connect(closing, &QPushButton::clicked, &panel, [closing] { delete closing; });
    sendMouse(QEvent::MouseButtonPress, closing);
    sendMouse(QEvent::MouseButtonRelease, closing);
    require(!guard, "Button click did not delete its target");
    {
        // A row with a description and a typeface preview paints the
        // description beside the preview, so it measures that narrower width.
        using namespace kobalt::ui;
        const QString description =
                "Shown for the whole book. Change it here to use another typeface for body "
                "text, notes and captions, while headings keep the typeface the publisher chose.";
        const int width = 420;
        CaptionButton plain(CaptionButton::Presentation::ListAction, &panel);
        plain.setText("Typeface");
        plain.setDescription(description);
        CaptionButton previewed(CaptionButton::Presentation::ListAction, &panel);
        previewed.setText("Typeface");
        previewed.setDescription(description);
        previewed.setTypefacePreview("IBM Plex Sans");
        const int measured = previewed.heightForWidth(width);
        require(measured == plain.heightForWidth(width - px(88) - px(20)),
                qPrintable(QStringLiteral("A previewed row measured %1 px, but its narrower "
                                          "description needs %2 px")
                                   .arg(measured)
                                   .arg(plain.heightForWidth(width - px(88) - px(20)))));
    }
    for (auto presentation : { kobalt::ui::CaptionButton::Presentation::Caption,
                               kobalt::ui::CaptionButton::Presentation::ListAction }) {
        using namespace kobalt::ui;
        PaintCountingCaptionButton action(presentation, &panel);
        action.setText("Action");
        action.setGeometry(0, 0, 260, 120);
        action.show();
        app.processEvents();
        int clicks = 0, paintsAtAction = -1;
        QObject::connect(&action, &QPushButton::clicked, &panel, [&] {
            ++clicks;
            paintsAtAction = action.paints;
        });
        action.setCaption("Page 4");
        action.setRule(Qt::BottomEdge);
        action.setChevron(false);
        action.setIconVisible(false);
        app.processEvents();
        require(clicks == 0 && action.caption() == "Page 4"
                        && action.presentation() == presentation,
                "Action presentation setters emit user intent or lose their value");
        action.paints = 0;
        action.setCaption("Page 4");
        action.setRule(Qt::BottomEdge);
        action.setChevron(false);
        action.setIconVisible(false);
        app.processEvents();
        require(action.paints == 0, "Unchanged action presentation schedules another paint");
        sendMouse(QEvent::MouseButtonPress, &action);
        app.processEvents();
        action.paints = 0;
        sendMouse(QEvent::MouseButtonRelease, &action);
        require(clicks == 1 && paintsAtAction == 0, "Action bypasses release paint batching");
        app.processEvents();
        require(action.paints > 0, "Action loses its released repaint");
        sendMouse(QEvent::MouseButtonPress, &action);
        QMouseEvent move(QEvent::MouseMove, QPointF(-10, -10), action.mapToGlobal(QPoint(-10, -10)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&action, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-10, -10),
                            action.mapToGlobal(QPoint(-10, -10)), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(&action, &release);
        require(clicks == 1 && !action.isDown(),
                "Dragging outside an action still clicks or stays pressed");
        sendMouse(QEvent::MouseButtonPress, &action);
        action.setEnabled(false);
        sendMouse(QEvent::MouseButtonRelease, &action);
        require(clicks == 1 && !action.isDown(), "Disabled action still clicks or stays pressed");
        action.hide();
        PaintCountingPanel actionHost;
        actionHost.resize(300, 150);
        actionHost.show();
        auto *hidden = new CaptionButton(presentation, &actionHost);
        hidden->setGeometry(10, 10, 260, 120);
        hidden->show();
        QObject::connect(hidden, &QPushButton::clicked, &actionHost, [hidden] { hidden->hide(); });
        app.processEvents();
        sendMouse(QEvent::MouseButtonPress, hidden);
        app.processEvents();
        actionHost.painted = QRegion();
        sendMouse(QEvent::MouseButtonRelease, hidden);
        app.processEvents();
        require(actionHost.painted.contains(hidden->geometry()),
                "Hidden action leaves its pressed background behind");
        auto *removed = new CaptionButton(presentation, &actionHost);
        removed->setGeometry(10, 10, 260, 120);
        removed->show();
        QPointer<CaptionButton> retained(removed);
        QObject::connect(removed, &QPushButton::clicked, &actionHost,
                         [removed] { delete removed; });
        sendMouse(QEvent::MouseButtonPress, removed);
        sendMouse(QEvent::MouseButtonRelease, removed);
        require(!retained, "Action cannot be deleted during its click callback");
    }
    {
        using namespace kobalt::ui;
        QWidget actionHost;
        auto *actions = new QVBoxLayout(&actionHost);
        int clicks = 0;
        auto *action = makeCaptionButton(&actionHost, actions, "typedAction", "Continue",
                                         [&] { ++clicks; });
        require(action->parentWidget() == &actionHost && actions->indexOf(action) == 0
                        && action->focusPolicy() == Qt::NoFocus
                        && action->objectName() == "typedAction"
                        && action->presentation() == CaptionButton::Presentation::ListAction,
                "Action factory loses its layout, ownership, identity or focus policy");
        action->click();
        require(clicks == 1, "Action factory does not connect its callback");
    }
    {
        // A list action with a note centres both lines on their letters: from
        // the label's capitals to the note's baseline, as Restore defaults shows.
        using namespace kobalt::ui;
        QWidget actionHost;
        actionHost.setStyleSheet("background:white;");
        auto *actions = new QVBoxLayout(&actionHost);
        auto *action = makeCaptionButton(&actionHost, actions, "notedAction",
                                         "Restore appearance defaults", [] { });
        action->setCaption("ASKS FIRST");
        action->setChevron(true);
        action->setIconVisible(false);
        action->setFont(interfaceFont(metrics::text::secondary));
        action->setFixedSize(900, metrics::about::actionHeight);
        actionHost.show();
        app.processEvents();
        const auto image = action->grab().toImage();
        const int textRight = image.width() - int(metrics::chrome::actionRight);
        QVector<int> inkRows;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < textRight; ++x)
                if (qGray(image.pixel(x, y)) < 128) {
                    inkRows.append(y);
                    break;
                }
        require(!inkRows.isEmpty(), "List action drew no text");
        // The note is the last group of rows; its baseline is the commonest column bottom.
        int noteTop = inkRows.last();
        for (int i = inkRows.size() - 1; i > 0 && inkRows[i] - inkRows[i - 1] <= 2; --i)
            noteTop = inkRows[i - 1];
        QHash<int, int> bottoms;
        for (int x = 0; x < textRight; ++x)
            for (int y = image.height() - 1; y >= noteTop; --y)
                if (qGray(image.pixel(x, y)) < 128) {
                    ++bottoms[y];
                    break;
                }
        int baseline = noteTop, most = 0;
        for (auto it = bottoms.cbegin(); it != bottoms.cend(); ++it)
            if (it.value() > most) {
                most = it.value();
                baseline = it.key();
            }
        const qreal offset = (inkRows.first() + baseline) / 2.0 - (image.height() - 1) / 2.0;
        require(qAbs(offset) <= 1.5, "List action text is not centred on its letters");
    }
    {
        using namespace kobalt::ui;
        QWidget owner;
        auto *row = makeCaptionButton(&owner, nullptr, "typefacePreview", "Typeface", [] { });
        row->setCaption("SELECTED FACE");
        row->setFixedSize(900, metrics::about::actionHeight);
        owner.show();
        row->show();
        for (bool dark : { false, true }) {
            QPalette colors = originalPalette;
            colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
            colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
            row->setPalette(colors);
            row->setTypefacePreview({});
            app.processEvents();
            const auto plain = row->grab().toImage();
            const QRect preview(row->width() - metrics::chrome::actionRight - px(88), 0, px(88),
                                row->height());
            const auto empty = plain.copy(preview);
            row->setTypefacePreview(interfaceFont().family());
            const auto sans = row->grab().toImage();
            require(sans.copy(preview) != empty, "Typeface row did not draw its Aa preview");
            row->setTypefacePreview(chromeFont().family());
            const auto mono = row->grab().toImage();
            require(mono.copy(preview) != sans.copy(preview),
                    "Typeface row reused the previous face");
            require(mono.copy(0, 0, row->width() - metrics::chrome::actionRight - px(108),
                              row->height())
                            == plain.copy(0, 0,
                                          row->width() - metrics::chrome::actionRight - px(108),
                                          row->height()),
                    "Typeface preview moved the row label or caption");
            row->setTypefacePreview({});
            require(row->grab().toImage() == plain,
                    "Clearing a typeface preview left sample pixels behind");
        }
    }
    {
        QWidget host;
        host.resize(800, 600);
        QWidget paper(&host);
        paper.setGeometry(host.rect());
        kobalt::ui::PageScrubber scrubber(&host);
        scrubber.setGeometry(host.rect());
        host.show();
        scrubber.show();
        scrubber.setBarVisible(false);
        require(host.childAt(host.rect().center()) == &paper,
                "An empty scrubber intercepted a tap on the page");
        scrubber.setImageAction("Zoom image");
        auto *button = scrubber.findChild<QPushButton *>("scrubberImage");
        require(button && host.childAt(button->mapTo(&host, button->rect().center())) == button,
                "Restoring a scrubber action must make it tappable again");
        scrubber.setImageAction({});
        require(host.childAt(host.rect().center()) == &paper,
                "Removing the last scrubber action must expose the page again");
        scrubber.showCurrentPage();
        require(host.childAt(host.rect().center()) != &paper,
                "An active preview must receive the tap even with the bar hidden");
        scrubber.cancel();
        require(host.childAt(host.rect().center()) == &paper,
                "Cancelling the preview must return taps to the page");
    }
    {
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.resize(800, 1200);
        scrubber.setBook(2, 6, {}, { 600, 900 });
        QVector<int> requests;
        scrubber.previewRequested = [&](int page, QSize) { requests.append(page); };
        scrubber.show();
        scrubber.showCurrentPage();
        QImage image(4, 6, QImage::Format_RGB32);
        image.fill(Qt::white);
        scrubber.setPreview(2, image);
        scrubber.setPreview(1, image);
        require((!scrubber.previewReady() && requests == QVector<int>{ 2, 1, 3 }),
                "The strip waits for the center and both neighbors");
        scrubber.setPreview(3, image);
        require(scrubber.previewReady(), "The complete strip is ready");
        requests.clear();
        scrubber.turnPreview(1);
        require((!scrubber.previewReady() && requests == QVector<int>{ 4 }),
                "A one-page move requests only the new neighbor");
        scrubber.turnPreview(-1);
        scrubber.setPreview(4, image);
        require((!scrubber.previewReady() && requests == QVector<int>{ 4, 1 }),
                "Reversing direction ignores the old reply and reuses both overlapping pages");
        scrubber.setPreview(1, image);
        require(scrubber.previewReady() && scrubber.selectedPage() == 2,
                "The replacement reply completes the reversed strip");
    }
    {
        // A chapter beyond the page range previews the last page only once.
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.setChapterJumps(true);
        scrubber.setBook(0, 8, { { 0, "First" }, { 8, "Last" } }, {});
        scrubber.show();
        int requests = 0;
        scrubber.previewRequested = [&](int page, QSize) {
            ++requests;
            scrubber.setPreview(page, QImage(1, 1, QImage::Format_RGB32));
        };
        auto *next = scrubber.findChild<QPushButton *>("navigationNext");
        require(next && next->isEnabled(), "Missing next chapter action");
        next->click();
        require(scrubber.previewReady() && scrubber.selectedPage() == 7,
                "Last page preview missing");
        require(scrubber.property("preview_page").toInt() == 7,
                "Chapter jump published a page outside the book");
        const int initialRequests = requests;
        next->click();
        require(requests == initialRequests, "Repeated chapter jump discarded prepared previews");
    }
    {
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.setChapterBar(true);
        scrubber.setBook(2, 8, {}, {});
        scrubber.show();
        scrubber.showCurrentPage();
        scrubber.beginNavigation();
        scrubber.setChapterBar(false, true);
        scrubber.setBook(1100, 2400, {}, {});
        scrubber.showCurrentPage();
        const auto *slider = scrubber.slider();
        require(scrubber.selectedPage() == 1100 && slider->value() == 1100 && slider->minimum() > 0
                        && slider->maximum() < 2399
                        && slider->maximum() - slider->minimum() + 1 <= 1000,
                "Whole-book Navigate handoff lost the initial zoom range");
    }
    {
        using namespace kobalt::ui;
        PageScrubber scrubber(nullptr);
        scrubber.resize(1000, 700);
        int imageOpens = 0, imageDismissals = 0, returns = 0, stays = 0;
        scrubber.imageRequested = [&] { ++imageOpens; };
        scrubber.imageDismissed = [&] { ++imageDismissals; };
        scrubber.returnRequested = [&] { ++returns; };
        scrubber.stayRequested = [&] { ++stays; };
        scrubber.setImageAction("Zoom image");
        auto *imageAction = scrubber.findChild<QPushButton *>("scrubberImage");
        require(imageAction && !imageAction->isHidden(), "Image suggestion is missing");
        imageAction->click();
        scrubber.findChild<QPushButton *>("scrubberImageDismiss")->click();
        require(imageOpens == 1 && imageDismissals == 1 && !returns && !stays,
                "Image suggestion dispatched return actions");
        scrubber.setReturnAction("Return to page 8", "Chapter");
        auto *returnAction = scrubber.findChild<QPushButton *>("scrubberReturn");
        require(returnAction && returnAction->text() == "Return to page 8",
                "Image suggestion displaced return action");
        require(!imageAction->isHidden() && !returnAction->isHidden(),
                "Roomy layout did not show both actions");
        require(imageAction->geometry().right() < returnAction->geometry().left(),
                "Image and return actions overlap");
        imageAction->click();
        scrubber.findChild<QPushButton *>("scrubberImageDismiss")->click();

        returnAction->click();
        scrubber.findChild<QPushButton *>("scrubberStay")->click();
        require(returns == 1 && stays == 1 && imageOpens == 2 && imageDismissals == 2,
                "Return action dispatched image actions");
        scrubber.show();
        scrubber.resize(400, 700);
        app.processEvents();
        require(imageAction->isHidden() && !returnAction->isHidden(),
                "Narrow layout hid Return or squeezed both actions");
        scrubber.resize(1000, 700);
        app.processEvents();
        require(!imageAction->isHidden() && !returnAction->isHidden(),
                "Widening did not restore both actions");
        // Every shown action keeps its full label; resizing across the threshold is reversible.
        for (int width = 400; width <= 1100; width += 10) {
            scrubber.resize(width, 700);
            app.processEvents();
            if (!imageAction->isHidden()) {
                require(imageAction->width() >= imageAction->sizeHint().width(),
                        "Image label was squeezed");
                require(returnAction->width() >= returnAction->sizeHint().width(),
                        "Return label was squeezed");
                const auto *dismiss = scrubber.findChild<QPushButton *>("scrubberImageDismiss");
                require(dismiss->geometry().right() < returnAction->x(),
                        "Image close overlaps Return");
            }
        }
        scrubber.setReturnAction({}, {});
        require(!imageAction->isHidden(), "Clearing return action lost image suggestion");
        scrubber.setImageAction({});
        require(!scrubber.hasActions(), "Dismissed actions left a floating button");
        QVector<QPair<int, QString>> chapters{
            { 0, "Start" }, { 200, "Middle" }, { 900, "Later" }, { 1500, "End" }
        };
        const auto checkMarkers = [&] {
            auto *actual = scrubber.slider();
            SettingSlider expected(nullptr, actual->minimum(), actual->maximum());
            expected.setPalette(actual->palette());
            require(actual->isEnabled() == (actual->maximum() > actual->minimum()),
                    "Page slider enablement does not match its page range");
            expected.setEnabled(actual->isEnabled());
            expected.resize(actual->size());
            expected.setDotMarkers(true);
            expected.setValue(actual->value());
            QVector<int> markers;
            for (const auto &chapter : chapters)
                markers.append(chapter.first);
            expected.setMarkers(markers);
            require(actual->grab().toImage() == expected.grab().toImage(),
                    "Scrubber chapter markers changed after a page, chapter or range update");
        };
        scrubber.setBook(0, 2000, chapters, { 1072, 1448 });
        checkMarkers();
        scrubber.setBook(20, 2000, chapters, { 1072, 1448 });
        checkMarkers();
        scrubber.setBook(1600, 2000, chapters, { 1072, 1448 });
        checkMarkers();
        scrubber.findChild<QPushButton *>("scrubberZoomIn")->click();
        checkMarkers();
        scrubber.findChild<QPushButton *>("scrubberZoomOut")->click();
        checkMarkers();
        chapters = { { 1300, "Replacement" }, { 1700, "Last" } };
        scrubber.setBook(1600, 2000, chapters, { 1072, 1448 });
        checkMarkers();
        chapters.clear();
        scrubber.setBook(1600, 2000, chapters, { 1072, 1448 });
        checkMarkers();
        chapters = { { 0, "Only" } };
        scrubber.setBook(0, 1, chapters, { 1072, 1448 });
        checkMarkers();
    }
    kobalt::ui::SettingSlider slider(&panel, 0, 100);
    slider.resize(300, 72);
    slider.show();
    slider.setValue(20);
    slider.setMarkers({ -1, 0, 50, 50, 100, 101 });
    for (const bool dark : { false, true }) {
        QPalette sliderPalette = originalPalette;
        sliderPalette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        sliderPalette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        slider.setPalette(sliderPalette);
        app.processEvents();
        const auto sliderImage = slider.grab().toImage();
        for (const int x : { int(kobalt::ui::metrics::control::sliderInset), 150,
                             slider.width() - kobalt::ui::metrics::control::sliderInset })
            require(qGray(sliderImage.pixel(
                            x,
                            kobalt::ui::metrics::control::sliderMarkerTop
                                    + kobalt::ui::metrics::control::sliderMarkerHeight / 2))
                            == (dark ? 255 : 0),
                    "Slider did not draw a bounded marker above its track");
        require(qGray(sliderImage.pixel(100,
                                        kobalt::ui::metrics::control::sliderMarkerTop
                                                + kobalt::ui::metrics::control::sliderMarkerHeight
                                                        / 2))
                        == (dark ? 0 : 255),
                "Slider drew an out-of-range marker");
    }
    int commits = 0, lastValue = -1;
    slider.committed = [&](int value) {
        ++commits;
        lastValue = value;
    };
    auto slide = [&](QEvent::Type type, int x) {
        const QPointF local(x, 36), global = slider.mapToGlobal(local.toPoint());
        QMouseEvent event(
                type, local, global, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&slider, &event);
    };
    slide(QEvent::MouseButtonPress, 25);
    slide(QEvent::MouseMove, 200);
    require(commits == 0 && slider.value() == 70, "Slider applied its draft before release");
    slide(QEvent::MouseButtonRelease, 275);
    require(commits == 1 && lastValue == 100, "Slider did not apply its released target once");
    slide(QEvent::MouseButtonPress, 25);
    slider.hide();
    slider.show();
    slide(QEvent::MouseButtonRelease, 25);
    require(commits == 1 && slider.value() == 100, "Hidden slider applied an abandoned gesture");
    slide(QEvent::MouseButtonPress, 25);
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(&slider, &cancel);
    slide(QEvent::MouseButtonRelease, 25);
    require(commits == 1 && slider.value() == 100, "Cancelled slider applied an abandoned gesture");
    slider.setRange(0, 0);
    slide(QEvent::MouseButtonPress, 25);
    slide(QEvent::MouseButtonRelease, 275);
    require(commits == 1 && slider.value() == 0, "Single-page slider emitted a jump");
    slider.setRange(23, 48);
    slider.setMarkers({ 23, 24, 26, 28, 48 }, kobalt::ui::SettingSlider::MarkerMode::Checkpoints);
    slider.resize(450, 72);
    for (const auto point : { QPoint(25, 23), QPoint(125, 24), QPoint(225, 26), QPoint(325, 28),
                              QPoint(375, 38), QPoint(425, 48) }) {
        slide(QEvent::MouseButtonPress, point.x());
        slide(QEvent::MouseButtonRelease, point.x());
        require(slider.value() == point.y(),
                "Checkpoint drag did not interpolate sizes beyond Large");
    }
    slider.nudge(-1);
    require(slider.value() == 47, "Checkpoint minus skipped a fine size");
    slider.setValue(24);
    slider.nudge(-1);
    require(slider.value() == 23, "Minus from Small did not reach Off");
    slider.nudge(1);
    require(slider.value() == 24, "Plus from Off did not enable Small");
    slider.setRange(100, 300);
    const QVector<int> spacingStops{ 100, 110, 120, 130, 140, 150, 175, 200, 250, 300 };
    slider.setMarkers(spacingStops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    const int inset = kobalt::ui::metrics::control::sliderInset;
    slider.resize(360 + 2 * inset, 72);
    for (int index = 0; index < spacingStops.size(); ++index) {
        const int x = inset + 40 * index;
        slide(QEvent::MouseButtonPress, x + (index == spacingStops.size() - 1 ? -12 : 12));
        require(slider.value() == spacingStops[index],
                "Pointer did not snap to equally spaced line-height stops");
        slide(QEvent::MouseButtonRelease, x);
        slider.nudge(1);
        require(slider.value() == qMin(300, spacingStops[index] + 1),
                "Plus skipped a granular line-height value");
        slider.nudge(-1);
        require(slider.value() == (index == spacingStops.size() - 1 ? 299 : spacingStops[index]),
                "Minus snapped instead of changing line height by one percent");
    }
    slider.setRange(14, 96);
    slider.setSingleStep(2);
    const QVector<int> sizeStops{ 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 48, 56, 64, 80, 96 };
    slider.setMarkers(sizeStops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    slider.resize(560 + 2 * inset, 72);
    for (int index = 0; index < sizeStops.size(); ++index) {
        const int x = inset + 40 * index;
        slide(QEvent::MouseButtonPress, x);
        slide(QEvent::MouseButtonRelease, x);
        require(slider.value() == sizeStops[index], "Font size did not snap to its nonlinear stop");
    }
    slider.nudge(-1);
    require(slider.value() == 94, "Minus did not change 48 pt to 47 pt");
    slider.nudge(-1);
    require(slider.value() == 92, "Minus snapped instead of changing to 46 pt");
    slider.setRange(100, 300);
    slider.setSingleStep(1);
    slider.setMarkers(spacingStops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    slider.resize(360 + 2 * inset, 72);
    for (const bool dark : { false, true }) {
        QPalette colors = originalPalette;
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        slider.setPalette(colors);
        slider.setValue(151);
        const auto image = slider.grab().toImage();
        const int markerY = kobalt::ui::metrics::control::sliderMarkerTop
                + kobalt::ui::metrics::control::sliderMarkerHeight / 2;
        for (int index = 0; index < spacingStops.size(); ++index) {
            require(qGray(image.pixel(inset + 40 * index, markerY)) == (dark ? 255 : 0),
                    "Nonlinear slider marks were not equally spaced");
        }
        require(qGray(image.pixel(inset + 20, markerY)) == (dark ? 0 : 255),
                "Nonlinear slider drew a marker between its stops");
    }
    slider.setValue(151);
    const int beforeSnap = commits;
    slide(QEvent::MouseButtonPress, inset + 240);
    QApplication::sendEvent(&slider, &cancel);
    slide(QEvent::MouseButtonRelease, inset + 240);
    require(slider.value() == 151 && commits == beforeSnap,
            "Cancelling a snapped gesture lost the granular value");
    kobalt::ui::FontButton font(&panel);
    font.ensurePolished();
    font.resize(500, kobalt::ui::metrics::choices::fontButtonHeight);
    font.setFace("Sans");
    kobalt::ui::Panel dropdown(&panel,
                               kobalt::ui::Edges(Qt::LeftEdge) | Qt::RightEdge | Qt::BottomEdge);
    dropdown.resize(500, 200);
    for (const bool dark : { false, true }) {
        QPalette colors = originalPalette;
        const QColor ink = dark ? Qt::white : Qt::black;
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, ink);
        font.setPalette(colors);
        dropdown.setPalette(colors);
        QImage selector(font.size(), QImage::Format_RGB32),
                picker(dropdown.size(), QImage::Format_RGB32);
        selector.fill(Qt::red);
        picker.fill(Qt::red);
        font.render(&selector);
        dropdown.render(&picker);
        for (int y = 0; y < selector.height(); ++y)
            require(QColor::fromRgb(selector.pixel(0, y)) == ink
                            && QColor::fromRgb(selector.pixel(499, y)) == ink,
                    "Font selector has a broken border");
        for (int y = 0; y < picker.height(); ++y)
            require(QColor::fromRgb(picker.pixel(0, y)) == ink
                            && QColor::fromRgb(picker.pixel(499, y)) == ink,
                    "Font dropdown has a broken border");
        require(QColor::fromRgb(selector.pixel(250, selector.height() - 1)) == ink
                        && QColor::fromRgb(picker.pixel(250, 0)) == colors.color(QPalette::Window),
                "Font selector and dropdown doubled their shared border");
    }
    for (const int ppi : { 212, 227, 300 }) {
        kobalt::ui::setDensity(ppi);
        QTextDocument excerpt;
        excerpt.setHtml(QString("<div style=\"line-height:%1%\">First<br>Second</div>")
                                .arg(kobalt::ui::metrics::search::excerptLineHeight));
        const auto format = excerpt.begin().blockFormat();
        require(format.lineHeightType() == QTextBlockFormat::ProportionalHeight
                        && format.lineHeight() == 130,
                "Search excerpt line spacing changed with screen density");
    }
    for (const bool dark : { false, true }) {
        using namespace kobalt::ui;
        setDensity(designPpi);
        QWidget host;
        kobalt::ui::WidgetTheme::setDark(&host, dark);
        host.resize(1000, 1400);
        QPalette colors = originalPalette;
        const QColor paper = dark ? Qt::black : Qt::white, ink = dark ? Qt::white : Qt::black;
        colors.setColor(QPalette::Window, paper);
        colors.setColor(QPalette::WindowText, ink);
        host.setPalette(colors);
        styleRoot(&host);
        host.show();
        {
            // An action menu: header parts are optional, and a choice closes the menu first.
            QStringList calls;
            QImage cover(60, 90, QImage::Format_RGB32);
            cover.fill(Qt::darkBlue);
            ActionMenu menu(&host, { cover, "A book", "An author", "42% · 1 MB" },
                            { actionItem("Open", "open", ControlIcon::Dictionary,
                                         [&calls] { calls.append("open"); }),
                              { "Without icon", "plain", false, ControlIcon::More, {} } });
            menu.dismissed = [&calls] { calls.append("dismissed"); };
            menu.show();
            app.processEvents();
            require(menu.actions().size() == 2 && menu.action("open") && menu.action("plain")
                            && !menu.action("x"),
                    "Action menu rows are missing");
            auto *header = menu.findChild<QWidget *>("actionMenuHeader");
            require(header && header->accessibleName() == "A book An author 42% · 1 MB",
                    "Action menu header is incomplete");
            // The header is as tall as its thumbnail plus margins, without spare space.
            const auto margins = QMargins(metrics::notice::cardMargins);
            require(header->height()
                            == margins.top() + metrics::actionMenu::thumbnailHeight
                                    + margins.bottom(),
                    "Action menu header has spare height");
            require(menu.action("open")->width() >= menu.card()->width() - 4,
                    "Action menu rows do not span the card");
            const auto original = host.size();
            host.resize(600, host.height());
            app.processEvents();
            require(menu.card()->width() == host.width() - 2 * metrics::notice::sideClearance,
                    "Action menu did not refit after the window narrowed");
            host.resize(original);
            app.processEvents();
            menu.action("open")->click();
            require(calls == QStringList({ "dismissed", "open" }),
                    "Choosing an action did not close the menu first");
            ActionMenu plain(&host, {}, { { "Only", "only", false, ControlIcon::More, {} } });
            require(!plain.findChild<QWidget *>("actionMenuHeader"), "An empty header was shown");
        }
        {
            // A row measured before polishing used the application font, not
            // its style sheet font. On Kobo, Nickel's application font made
            // option rows too short and clipped the card around them.
            // The bundled monospace font wraps differently from the application font.
            const auto styled = QFontInfo(kobalt::ui::chromeFont()).family();
            require(styled != QApplication::font().family(),
                    "Option font check needs a font other than the application font");
            QWidget parent;
            parent.setStyleSheet(QString("*{font-family:\"%1\";}").arg(styled));
            const QString description =
                    "A description that is long enough to wrap onto several lines.";
            auto *reference = new DescribedOption("Option", description, &parent);
            reference->ensurePolished();
            require(reference->font().family() == styled,
                    "Option did not take its font from the style sheet");
            auto *early = new DescribedOption("Option", description, &parent);
            require(early->heightForWidth(320) == reference->heightForWidth(320),
                    "Option was measured with the application font before polishing");
        }
        {
            struct Action final : ActionButton
            {
                using ActionButton::ActionButton;
                int changes = 0;

                bool event(QEvent *event) override
                {
                    if (event->type() == WidgetTraits::changeEventType())
                        ++changes;
                    return ActionButton::event(event);
                }
            } action(&host);

            action.setPrimaryAction(false);
            action.setInvertsOnPress(false);
            action.setModalLeftRule(false);
            require(action.changes == 3, "Initial false action traits must notify independently");
            action.setPrimaryAction(false);
            action.setInvertsOnPress(false);
            action.setModalLeftRule(false);
            require(action.changes == 3, "Unchanged action traits notified twice");
        }
        ChoiceModal choice(&host, { "A required description", "A title", {} },
                           { "Cancel", "cancel" }, { "Continue", "continue" });
        choice.card()->fitToWidth(760);
        choice.show();
        app.processEvents();
        require(choice.primaryButton()->y() == choice.secondaryButton()->y(),
                "Short modal actions were not side by side");
        require(choice.secondaryButton()->x() < choice.primaryButton()->x(),
                "Secondary modal action was not on the left");
        require(WidgetTraits::isPrimaryAction(choice.primaryButton())
                        && !WidgetTraits::isPrimaryAction(choice.secondaryButton()),
                "Modal action appearances were reversed");
        require(WidgetTraits::hasModalLeftRule(choice.primaryButton())
                        && !WidgetTraits::hasModalLeftRule(choice.secondaryButton()),
                "The divider belongs on the right action only");
        for (auto *button : { choice.primaryButton(), choice.secondaryButton() }) {
            const auto fill = paper;
            const auto hasLabel = [](const QImage &image, const QColor &background) {
                int inkPixels = 0;
                for (int y = 10; y < image.height() - 10; ++y)
                    for (int x = 10; x < image.width() - 10; ++x)
                        if (QColor::fromRgba(image.pixel(x, y)) != background)
                            ++inkPixels;
                return inkPixels > 20;
            };
            const auto normal = button->grab().toImage();
            require(QColor::fromRgba(normal.pixel(5, 5)) == fill,
                    "Modal action has the wrong background");
            require(hasLabel(normal, fill), "Modal action label disappeared into its background");
            button->setDown(true);
            app.processEvents();
            require(QColor::fromRgba(button->grab().toImage().pixel(5, 5))
                            == QColor(dark ? "#333333" : "#dddddd"),
                    "Pressed modal action has the wrong background");
            require(hasLabel(button->grab().toImage(), QColor(dark ? "#333333" : "#dddddd")),
                    "Pressed modal action label disappeared");
            button->setDown(false);
            button->setEnabled(false);
            app.processEvents();
            require(hasLabel(button->grab().toImage(), paper),
                    "Disabled modal action label disappeared");
            button->setEnabled(true);
        }
        // Async descriptions must resize nested headings after the initial short message.
        choice.descriptionLabel()->setText(
                "On this device · 12.3%\nLocal chapter\n\nSynced position · 45.6%\nRemote "
                "chapter\nDevice: Test reader\nSynced: 8 Nov 2026 09:00\n\nThe synced position "
                "is ahead.");
        choice.fitCard();
        app.processEvents();
        auto *body = choice.descriptionLabel();
        require(body->height() >= body->heightForWidth(body->width()),
                "Updated modal description is clipped inside its heading");
        const int expandedHeight = choice.card()->height();
        body->setText("A short result");
        choice.fitCard();
        app.processEvents();
        require(choice.card()->height() < expandedHeight
                        && body->height() >= body->heightForWidth(body->width()),
                "Updated modal kept the previous description's height");
        choice.primaryButton()->setText("Use this font as my default for all books");
        choice.card()->fitToWidth(400);
        app.processEvents();
        require(choice.primaryButton()->y() < choice.secondaryButton()->y(),
                "Long modal actions were not stacked");
        require(!WidgetTraits::hasModalLeftRule(choice.primaryButton())
                        && !WidgetTraits::hasModalLeftRule(choice.secondaryButton()),
                "Stacked modal actions kept a vertical divider");
        require(choice.primaryButton()->height() >= choice.secondaryButton()->height(),
                "Long modal action lost its wrapping space");
        require(choice.card()->rect().contains(choice.primaryButton()->geometry()),
                "Modal action escaped its card");
        choice.primaryButton()->setText("Yes");
        choice.card()->fitToWidth(760);
        app.processEvents();
        require(choice.primaryButton()->y() == choice.secondaryButton()->y(),
                "Modal actions did not return to one row");
        require(WidgetTraits::hasModalLeftRule(choice.primaryButton()),
                "Side-by-side modal actions lost their divider after stacking");
        {
            PopupCard resizing(&host);
            auto *body = resizing.message(
                    "This description wraps at a narrow width and must shrink when the card grows wider.",
                    "resizingDescription");
            resizing.fitToWidth(400);
            const int narrowHeight = body->height();
            resizing.fitToWidth(760);
            require(body->height() < narrowHeight,
                    "Modal description kept its narrow wrapping after widening");
            setTreeLook(body, looks::font(48));
            resizing.fitToWidth(760);
            const int largeHeight = body->height();
            setTreeLook(body, looks::font(24));
            resizing.fitToWidth(760);
            require(body->height() < largeHeight,
                    "Modal description kept its previous font height");
        }
        QImage image(320, 120, QImage::Format_RGB32);
        image.fill(Qt::green);
        NoticeModal notice(&host, { {}, "Title without a body", image }, { "OK", "ok" });
        notice.card()->fitToWidth(400);
        notice.show();
        app.processEvents();
        require(notice.card()->findChildren<QLabel *>().size() == 2,
                "Optional body left an empty label");
        require(!notice.descriptionLabel(), "Notice without a body created a description");
        require(choice.descriptionLabel()->textFormat() == Qt::PlainText,
                "Modal description interpreted markup");
        require(notice.card()->findChildren<QPushButton *>().size() == 1,
                "Notice did not have exactly one action");
        require(!notice.card()->grab().isNull(), "Modal with an image could not be painted");
        host.resize(380, 1000);
        app.processEvents();
        require(choice.card()->width() <= host.width() - 2 * int(metrics::notice::sideClearance),
                "Modal ignored the screen side clearance");
        require(choice.rect().contains(choice.card()->geometry()),
                "Resized modal card escaped its screen");
    }
    {
        // Export destinations include the full path, including long profile paths.
        kobalt::ui::setDensity(kobalt::ui::designPpi);
        kobalt::ui::setLargeText(1.5);
        QWidget landscape;
        landscape.resize(1448, 1072);
        const QString description =
                "Export all annotations from Trevelyan's Type Tester as a compressed HTML file? "
                "Unarchive the ZIP to open the HTML file.\n\nSave to /"
                + QString("a-long-worktree-directory/").repeated(12) + "annotations/book-html.zip.";
        kobalt::ui::ChoiceModal confirmation(&landscape, { description, "Export annotations?", {} },
                                             { "Cancel", "cancel" }, { "Export", "export" });
        confirmation.card()->fitToWidth(760);
        landscape.show();
        confirmation.show();
        app.processEvents();
        require(landscape.rect().contains(confirmation.card()->geometry()),
                "A long export destination pushed the large-text landscape dialog outside the screen");
        kobalt::ui::setLargeText(1);
    }
    kobalt::ui::setDensity(kobalt::ui::designPpi);
    std::puts(
            "PASS: shared navigation, release-only sliders, continuous picker borders, actions and dark styling");
}
