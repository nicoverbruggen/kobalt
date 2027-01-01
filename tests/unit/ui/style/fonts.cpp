#include "support/reading_density.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "assets/assets.h"
#include "assets/font_catalog.h"
#include "font_fixtures.h"
#include "reader_inputs.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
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
#include <cstdio>
#include "check.h"

namespace {
// Tells which file a family draws with, by comparing with the same bytes
// registered under a name of their own.
bool drawsWithFile(const QFont &font, const QString &path, const QString &name)
{
    using namespace kobalt::ui;
    require(registerPrivateInterfaceFont(path, name), "Cannot register the comparison font");
    auto reference = font;
    reference.setFamily(name);
    const auto drawn = renderPrivateText("iiiiWWWW", font).image;
    return !drawn.isNull() && drawn == renderPrivateText("iiiiWWWW", reference).image;
}

void checkSharedFamilyName()
{
    using namespace kobalt::ui;
    // Model two catalog widths with the same FreeType family and distinct glyphs.
    QTemporaryDir folder;
    require(folder.isValid(), "Cannot create shared font family fixture");
    const auto &assets = kobalt::test::readerAssets();
    const auto family = QStringLiteral("Side Font");
    const auto narrow = family + " Condensed";
    const auto regular = folder.filePath("Regular.ttf");
    const auto condensed = folder.filePath("Condensed.ttf");
    const auto bold = folder.filePath("Condensed-Bold.ttf");
    require(kobalt::test::renamedFontFixture(assets.file("fonts/ebook-core/NV_Charis-Regular.ttf"),
                                             regular, "NV Charis", family)
                    && kobalt::test::renamedFontFixture(
                            assets.file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                            condensed, "NV Bitter", family)
                    && kobalt::test::renamedFontFixture(
                            assets.file("fonts/ebook-supplemental/NV_Bitter-Bold.ttf"), bold,
                            "NV Bitter", family),
            "Cannot prepare fonts with a shared family name");
    const auto draw = [](const QString &name) {
        QFont font(name);
        font.setPixelSize(36);
        return renderPrivateText("Hamburgefonts", font);
    };
    require(registerPrivateInterfaceFont(regular, family), "Cannot register regular control");
    const auto control = draw(family);
    forgetPrivateInterfaceFonts(folder.path());
    require(registerPrivateInterfaceFont(condensed, narrow)
                    && registerPrivateInterfaceFont(bold, narrow),
            "Cannot register condensed family");
    const auto first = draw(narrow);
    require(!first.image.isNull() && !control.image.isNull() && first.image != control.image
                    && draw(family).image == first.image,
            "The shared family name must still work before Regular is selected");
    require(registerPrivateInterfaceFont(regular, family), "Cannot switch to Regular");
    const auto switched = draw(family);
    require(switched.image == control.image && switched.advance == control.advance
                    && draw(narrow).image == first.image,
            "Switching from Condensed to Regular must keep both faces distinct");
    QFont emphasis(family);
    emphasis.setPixelSize(36);
    emphasis.setBold(true);
    require(drawsWithFile(emphasis, bold, "Bold control"),
            "A matching bold style must still win over a regular face");
    forgetPrivateInterfaceFonts(folder.path());
}
} // namespace

void checkFonts()
{
    {
        using namespace kobalt::ui;
        checkSharedFamilyName();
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
                require(drawsWithFile(changed,
                                      kobalt::test::readerAssets().file(
                                              "fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                                      "Original folder font"),
                        "Cannot load original font bytes");
                previous = renderPrivateText("iiiiWWWW", changed).image;
                tinted = tintedPrivateText(previous, Qt::gray);
            }
            replace(bold);
            forgetPrivateInterfaceFonts(folder.path());
            if (loaded)
                require(tintedPrivateText(previous, Qt::gray).constBits() != tinted.constBits(),
                        "Forgetting a font retained its tinted line");
            require(!privateInterfaceFontRegistered(family),
                    "Removed font registration survived refresh");
            require(registerPrivateInterfaceFont(path, family)
                            && drawsWithFile(changed,
                                             kobalt::test::readerAssets().file(
                                                     "fonts/ebook-supplemental/NV_Bitter-Bold.ttf"),
                                             "Replacement folder font"),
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
                            && privateFontCovers(QFont(family), "Reading"),
                    "The refreshed folder did not register its repaired font");
            forgetPrivateInterfaceFonts(folder.path());
        }
        const auto alias = QStringLiteral("Dictionary private-only canary");
        require(registerPrivateInterfaceFont(
                        kobalt::test::readerAssets().file("fonts/NotoSansMath-Regular.ttf"), alias),
                "Cannot retain the dictionary canary font");
        QFont font(alias);
        font.setPixelSize(36);
        require(privateFontCovers(font, QStringLiteral("Reading")),
                "A registered face must cover the letters that it has");
        require(!privateFontCovers(font, QString::fromUtf8("A\xF4\x8F\xBF\xBF")),
                "A word with a letter that the face lacks must not count as covered");
        require(!privateFontCovers(QFont("Unregistered family"), QStringLiteral("Reading")),
                "An unknown family must not count as covering a word");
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
