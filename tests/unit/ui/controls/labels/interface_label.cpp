#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/page_heading.h"
#include "ui/style/private_text.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/radio_list.h"
#include "ui/style/theme.h"
#include "assets/assets.h"
#include "reader_inputs.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QFontInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QDir>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include <cstdio>
#include "check.h"

// A page heading that does not fit ends in an ellipsis, not in half a word.
static void checkShortenedPageHeading()
{
    const auto title = QStringLiteral("A page heading that does not fit");
    const auto draw = [](const QString &text, int width) {
        kobalt::ui::PageHeading heading(text);
        kobalt::ui::setTreeLook(&heading,
                                kobalt::ui::looks::brand(kobalt::ui::metrics::chrome::titleText));
        heading.resize(width, 80);
        heading.ensurePolished();
        QImage image(heading.size(), QImage::Format_RGB32);
        image.fill(Qt::white);
        heading.render(&image);
        return std::pair{ image, heading.font() };
    };
    const auto [narrow, font] = draw(title, 200);
    require(kobalt::ui::needsPrivateText(title, font), "The heading check needs the brand face");
    const auto shortened = kobalt::ui::elideInterfaceText(title, font, 200);
    require(shortened != title, "The heading check needs a title that does not fit");
    require(narrow == draw(shortened, 200).first, "A long page heading was cut off mid-word");
}

void checkInterfaceLabel(QApplication &app)
{
    checkShortenedPageHeading();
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
}
