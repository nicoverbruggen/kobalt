#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/page_scrubber.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/popup_card.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPageScrubber(QApplication &app)
{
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
}
