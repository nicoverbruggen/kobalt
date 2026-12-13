#include "support/diagnostics.h"
#include "support/reading_density.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "assets/assets.h"
#include "reader_inputs.h"
#include "app/reader/window/save_error_view.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QFileInfo>
#include <QJsonObject>
#include <QLineEdit>
#include <QDir>
#include <QFile>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include "check.h"

void checkPrivateInterfaceText(const kobalt::AssetBundle &assets);

void checkFontPreview()
{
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
            using Options = kobalt::SaveErrorOptions;
            const auto quit = savedLocally ? Options::Quit::CloseNow : Options::Quit::Unavailable;
            kobalt::SaveErrorView view(&parent, {}, { Options::Cause::TimedOut, quit });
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
}
