#include "support/reading_density.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/navigation/chapter_graph.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkBatteryIndicator(QApplication &app)
{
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
}
