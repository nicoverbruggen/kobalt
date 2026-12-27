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
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QMouseEvent>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPageScrubber(QApplication &app)
{
    {
        using namespace kobalt::ui;
        const int original = density();
        for (const int ppi : { 167, 200, 212, 227, 265, 300 }) {
            setDensity(ppi);
            QWidget host;
            styleRoot(&host);
            host.resize(1000, 700);
            PageScrubber scrubber(&host);
            scrubber.setGeometry(host.rect());
            scrubber.setBarVisible(false);
            host.show();
            scrubber.show();
            const auto *actions = scrubber.findChild<QWidget *>("scrubberActions");
            const int edge = metrics::control::border;
            const auto checkFrame = [&](const char *name) {
                app.processEvents();
                const auto *label = scrubber.findChild<QPushButton *>(name);
                require(actions && label && label->isVisible(), "Missing page navigation action");
                // The styled label can grow into the border. Measure the frame
                // independently, including the part under the dismiss target.
                const QRect frame(actions->x(), label->mapTo(&scrubber, QPoint()).y() - edge,
                                  actions->width(), metrics::scrubber::actionHeight);
                const auto inside = frame.adjusted(edge, edge, -edge, -edge);
                const auto pixels = scrubber.grab().toImage();
                const auto ink = scrubber.palette().color(QPalette::WindowText);
                require(pixels.rect().contains(frame), "Page navigation frame is clipped");
                for (int y = frame.top(); y <= frame.bottom(); ++y)
                    for (int x = frame.left(); x <= frame.right(); ++x)
                        if (!inside.contains(x, y))
                            require(pixels.pixelColor(x, y) == ink,
                                    "Page navigation action has a gap in its frame");
                const int mid = frame.center().y();
                for (const auto point : { QPoint(inside.left(), mid), QPoint(inside.right(), mid),
                                          inside.topLeft(), inside.bottomLeft() })
                    require(pixels.pixelColor(point) != ink,
                            "Page navigation action has a thick edge");
            };
            for (const bool attached : { false, true }) {
                scrubber.setActionsAttached(attached);
                scrubber.setReturnAction("Return to page 8", {});
                checkFrame("scrubberReturn");
                scrubber.setReturnAction({}, {});
                scrubber.setLinksAction("Links");
                checkFrame("scrubberLinks");
                scrubber.setLinksAction({});
                scrubber.setImageAction("Zoom image");
                checkFrame("scrubberImage");
                scrubber.setImageAction({});
            }
        }
        setDensity(original);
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
        scrubber.setBarVisible(true);
        scrubber.setPreviewDismissible(false);
        scrubber.setBook(1, 4, {}, { 600, 900 });
        scrubber.previewRequested = [](QVector<int>, QSize) { };
        scrubber.showCurrentPage();
        const auto center = scrubber.previewBounds().center();
        auto *target = host.childAt(center);
        require(target == &scrubber, "Navigate must cover the page while thumbnails load");
        const auto send = [&](QEvent::Type type, QPoint point) {
            QMouseEvent event(type, point, target->mapToGlobal(point), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
            QApplication::sendEvent(target, &event);
            require(event.isAccepted(), "Navigate lost input to the reading page");
        };
        send(QEvent::MouseButtonPress, center);
        send(QEvent::MouseButtonRelease, center);
        require(scrubber.selectedPage() == 1, "An early tap dismissed Navigate");
        send(QEvent::MouseButtonPress, center);
        send(QEvent::MouseButtonRelease, center - QPoint(200, 0));
        require(scrubber.selectedPage() == 2, "Navigate missed a swipe during loading");
    }
    {
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.resize(800, 1200);
        scrubber.setBook(2, 6, {}, { 600, 900 });
        QVector<int> requests;
        scrubber.previewRequested = [&](QVector<int> pages, QSize) { requests += pages; };
        scrubber.show();
        scrubber.showCurrentPage();
        require((requests == QVector<int>{ 2, 1, 3 }),
                "The first job must include every visible page before any reply");
        QImage image(4, 6, QImage::Format_RGB32);
        image.fill(Qt::black);
        const auto frame = [&] { return scrubber.grab().toImage().scaled(scrubber.size()); };
        const auto cards = frame();
        const auto center = scrubber.previewBounds();
        const auto paper = scrubber.palette().color(QPalette::Base);
        const auto ink = scrubber.palette().color(QPalette::Text);
        require(scrubber.mask().isEmpty() && cards.pixelColor(center.center()) == paper
                        && cards.pixelColor(center.topLeft()) == ink,
                "The first frame must show a blank page with its border");
        scrubber.setPreview(2, image);
        scrubber.setPreview(1, image);
        require(frame() == cards, "Partial replies must leave the blank cards in place");
        require((!scrubber.previewReady() && requests == QVector<int>{ 2, 1, 3 }),
                "The strip waits for the center and both neighbors");
        scrubber.setPreview(3, image);
        const auto filled = frame();
        require(filled.pixelColor(center.center()) == Qt::black,
                "The completed strip must fill the center page");
        for (const auto *name : { "previewPreviousPage", "previewNextPage" }) {
            const auto *side = scrubber.findChild<QWidget *>(name);
            require(side && side->isVisible(), "Missing side page");
            require(side->size() == center.size() && side->y() == center.y(),
                    "All three cards must use the same fitted image size");
            const auto visible = side->geometry().intersected(scrubber.rect());
            const auto point = visible.center() - QPoint(0, side->height() / 4);
            require(cards.pixelColor(point) == paper && filled.pixelColor(point) == Qt::black,
                    "The side pages must fill at the same contrast as the center");
            const int edge = visible.left() == 0 ? 0 : scrubber.width() - 1;
            const int y = visible.center().y();
            require(filled.pixelColor(edge, y) == paper,
                    "The paper inside the rounded tab must extend to the screen edge");
            bool hasInk = false;
            for (int offset = visible.width() / 5; offset < visible.width() / 2; ++offset)
                hasInk |= filled.pixelColor(qAbs(edge - offset), y) == ink;
            require(hasInk, "The edge tab must show a chevron");
        }
        require(scrubber.previewReady(), "The complete strip is ready");
        requests.clear();
        auto *next = scrubber.findChild<QPushButton *>("previewNextPage");
        next->click();
        require(scrubber.mask().isEmpty(), "A move must keep the previous strip visible");
        require((!scrubber.previewReady() && requests == QVector<int>{ 4 }),
                "A one-page move requests only the new neighbor");
        scrubber.refreshPageLabels();
        require(scrubber.slider()->value() == 2 && frame() == filled,
                "The caption and slider must stay with the visible strip while a side tap loads");
        scrubber.turnPreview(-1);
        scrubber.setPreview(4, image);
        require((!scrubber.previewReady() && requests == QVector<int>{ 4, 1 }),
                "Reversing direction ignores the old reply and reuses both overlapping pages");
        scrubber.setPreview(1, image);
        require(scrubber.previewReady() && scrubber.selectedPage() == 2,
                "The replacement reply completes the reversed strip");
        QImage white = image;
        white.fill(Qt::white);
        next->click();
        scrubber.setPreview(4, white);
        const auto moved = frame();
        const auto point = next->geometry().intersected(scrubber.rect()).center()
                - QPoint(0, next->height() / 4);
        require(scrubber.previewReady() && scrubber.slider()->value() == 3
                        && moved.pixelColor(point) == paper
                        && moved.pixelColor(center.center()) == Qt::black
                        && moved.copy(scrubber.panelBounds())
                                != filled.copy(scrubber.panelBounds()),
                "The new side page and position must appear together");
        next->click();
        next->click();
        require(scrubber.selectedPage() == 5 && frame() == moved,
                "Rapid taps must keep the last complete strip through the book boundary");
        scrubber.setPreview(5, {});
        require(scrubber.previewReady() && scrubber.selectedPage() == 3 && frame() == moved,
                "A failed turn must leave the visible page selected");
        scrubber.cancel();
        scrubber.showCurrentPage();
        scrubber.setPreview(2, {});
        scrubber.setPreview(1, image);
        scrubber.setPreview(3, image);
        require(!scrubber.previewReady() && frame() == cards,
                "A failed preview must leave the blank cards in place");
        scrubber.cancel();
        scrubber.showCurrentPage();
        scrubber.cancel();
        scrubber.setPreview(2, image);
        require(!scrubber.selecting() && !scrubber.previewReady(),
                "A late preview must not reopen Navigate");
    }
    {
        // Map buttons commit a single change without waiting for more input.
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.resize(800, 1200);
        scrubber.setBook(90, 240, {}, { 600, 900 });
        scrubber.show();
        QVector<int> requests;
        scrubber.previewRequested = [&](QVector<int> pages, QSize) { requests += pages; };
        scrubber.showCurrentPage();
        int page = 90;
        for (const auto *name : { "scrubberOverviewToggle", "scrubberZoomIn", "scrubberZoomOut",
                                  "scrubberOverviewToggle" }) {
            for (const int requested : requests)
                scrubber.setPreview(requested, QImage(4, 6, QImage::Format_RGB32));
            require(scrubber.previewReady(), "The map did not finish loading the strip");
            scrubber.turnPreview(1);
            ++page;
            requests.clear();
            auto *button = scrubber.findChild<QPushButton *>(name);
            require(button && button->isVisible() && button->isEnabled(),
                    "Missing book map button");
            button->click();
            require((requests == QVector<int>{ page, page - 1, page + 1 }),
                    "A map change must immediately request the pending page at the new size");
        }
    }
    {
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.resize(800, 1200);
        scrubber.setBook(80, 160, {}, { 600, 900 });
        QVector<int> requests;
        scrubber.previewRequested = [&](QVector<int> pages, QSize) { requests += pages; };
        scrubber.show();
        scrubber.showCurrentPage();
        auto *toggle = scrubber.findChild<QPushButton *>("scrubberOverviewToggle");
        auto *zoomIn = scrubber.findChild<QPushButton *>("scrubberZoomIn");
        auto *zoomOut = scrubber.findChild<QPushButton *>("scrubberZoomOut");
        require(toggle && zoomIn && zoomOut, "Missing book map controls");
        requests.clear();
        toggle->click();
        require(requests.size() == 3, "Opening the map must request previews at the new size");
        const auto pages = requests;
        requests.clear();
        QImage image(4, 6, QImage::Format_RGB32);
        image.fill(Qt::black);
        for (int page : pages)
            scrubber.setPreview(page, image);
        const auto bounds = scrubber.previewBounds();
        const int last = scrubber.slider()->maximum();
        zoomIn->click();
        require(scrubber.slider()->maximum() < last && scrubber.selectedPage() == 80
                        && scrubber.previewBounds() == bounds && scrubber.previewReady()
                        && requests.isEmpty(),
                "Zooming in discarded the prepared previews");
        zoomOut->click();
        require(scrubber.slider()->maximum() == last && scrubber.selectedPage() == 80
                        && scrubber.previewBounds() == bounds && scrubber.previewReady()
                        && requests.isEmpty(),
                "Zooming out discarded the prepared previews");
    }
    {
        // A chapter beyond the page range previews the last page only once.
        kobalt::ui::PageScrubber scrubber(nullptr);
        scrubber.setBook(0, 8, { { 0, "First" }, { 8, "Last" } }, {});
        scrubber.show();
        int requests = 0;
        scrubber.previewRequested = [&](QVector<int> pages, QSize) {
            ++requests;
            for (int page : pages)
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
