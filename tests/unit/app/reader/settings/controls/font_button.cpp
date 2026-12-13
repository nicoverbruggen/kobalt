#include "support/reading_density.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/text.h"
#include "ui/controls/panel.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QTextBlock>
#include <QtMath>
#include "check.h"

void checkFontButton(QWidget &panel, const QPalette &originalPalette)
{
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
}
