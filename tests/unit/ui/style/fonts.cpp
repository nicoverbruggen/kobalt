#include "support/reading_density.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "assets/assets.h"
#include "assets/font_catalog.h"
#include "reader_inputs.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLineEdit>
#include <QTemporaryDir>
#include <QFile>
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include <QRawFont>
#include <cstdio>
#include "check.h"

void checkFonts()
{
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
}
