#include "support/reading_density.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_row.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/panels/choice.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkChoiceScreen(QApplication &app)
{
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
}
