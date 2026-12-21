#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/options/radio_list.h"
#include "fixture.h"
#include "platform/api/display_refresh.h"

namespace desktop_tests {
void checkPageAnimationCompatibility(int preset, bool dark)
{
    for (const auto support : { PageAnimationSupport::Supported, PageAnimationSupport::Uncertain,
                                PageAnimationSupport::Unavailable }) {
        bool refreshAvailable = true;
        QList<bool> grayscale;
        Fixture fixture(
                dark, false, false, false, false, false,
                [support, &refreshAvailable, &grayscale](ReaderHostServices &services) {
                    services.display.softwarePageAnimations = false;
                    // Kobo installs the hook on first window registration.
                    services.display.animationSupport = [support] {
                        return platform::readerRefreshWindow() ? support
                                                               : PageAnimationSupport::Unavailable;
                    };
                    if (support == PageAnimationSupport::Supported) {
                        services.display.setSystemGrayscale = [&grayscale](bool on) {
                            grayscale.append(on);
                        };
                        const auto available = [&refreshAvailable] { return refreshAvailable; };
                        services.display.screenRefreshSupported = available;
                        services.display.strongPageTurnRefreshSupported = available;
                    } else {
                        services.display.strongPageTurnRefreshSupported = {};
                        if (support == PageAnimationSupport::Unavailable)
                            services.display.screenRefreshSupported = {};
                    }
                });
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        // A narrow screen opens Settings on its section list.
        QTRY_VERIFY(fixture.visible("settingsPageAnimations") || fixture.visible("settingsRail"));
        if (!fixture.visible("settingsPageAnimations"))
            QVERIFY(fixture.press("settingsDisplay"));
        QTRY_VERIFY(fixture.visible("settingsPageAnimations"));
        auto *option =
                dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsPageAnimations"));
        auto *modeCell = fixture.widget("settingsDarkMode");
        QVERIFY(option && modeCell);
        QTRY_VERIFY(fixture.reveal(option));
        QCOMPARE(option->isEnabled(), pageAnimationsAvailable(support));
        QCOMPARE(option->accessibleDescription(),
                 strings::get(support == PageAnimationSupport::Uncertain
                                      ? "settings.animations_uncertain_description"
                                      : support == PageAnimationSupport::Supported
                                      ? "settings.animations_description"
                                      : "settings.unsupported_description"));
        auto *accessible = QAccessible::queryAccessibleInterface(option);
        QVERIFY(accessible);
        QCOMPARE(accessible->text(QAccessible::Name),
                 strings::get("reader.enable_page_animations"));
        // The same type and inset as the other Settings rows.
        QCOMPARE(option->font(), modeCell->font());
        QCOMPARE(option->presentation().labelPixels, int(ui::metrics::chrome::labelText));
        QCOMPARE(option->presentation().descriptionPixels,
                 int(ui::metrics::chrome::descriptionText));
        QCOMPARE(option->presentation().horizontalInset, int(ui::metrics::chrome::inset));
        QVERIFY(option->height() >= option->heightForWidth(option->width()));
        QVERIFY(!option->isChecked());
        const auto state = support == PageAnimationSupport::Supported ? "supported"
                : support == PageAnimationSupport::Uncertain          ? "uncertain"
                                                                      : "unsupported";
        QVERIFY(capture(fixture,
                        screenshotVariant(preset, dark) + "-settings-animations-" + state));
        auto *gray = dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsSystemGrayscale"));
        QCOMPARE(bool(gray), support == PageAnimationSupport::Supported);
        if (gray) {
            QVERIFY(!gray->isChecked());
            QCOMPARE(gray->font(), option->font());
            QCOMPARE(gray->presentation().labelPixels, option->presentation().labelPixels);
            QCOMPARE(gray->presentation().descriptionPixels,
                     option->presentation().descriptionPixels);
            QCOMPARE(gray->presentation().horizontalInset, option->presentation().horizontalInset);
            QTRY_VERIFY(fixture.reveal(gray));
            QVERIFY(gray->height() >= gray->heightForWidth(gray->width()));
            QVERIFY(fixture.press("settingsSystemGrayscale"));
            QVERIFY(gray->isChecked() && grayscale.isEmpty());
        }
        QVERIFY(!fixture.widget("settingsPageTurnRefreshStrength"));
        auto *frequency =
                dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsScreenRefresh"));
        QCOMPARE(bool(frequency), support != PageAnimationSupport::Unavailable);
        if (support == PageAnimationSupport::Supported) {
            QVERIFY(frequency);
            QTRY_VERIFY(fixture.reveal(frequency));
            QVERIFY(fixture.press("settingsScreenRefresh"));
            QTRY_VERIFY(fixture.reveal(fixture.widget("refresh_manual")));
            QVERIFY(fixture.press("refresh_manual"));
            QTRY_VERIFY(!fixture.visible("refresh_manual"));
        }
        if (!fixture.visible("settingsSystem"))
            QVERIFY(fixture.press("settingsBack"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(openNitpicks(fixture));
        auto *strength = dynamic_cast<ui::CaptionButton *>(
                fixture.widget("settingsPageTurnRefreshStrength"));
        QCOMPARE(bool(strength), support == PageAnimationSupport::Supported);
        if (strength) {
            QCOMPARE(strength->font(), frequency->font());
            QVERIFY(revealNitpick(fixture, "settingsPageTurnRefreshStrength"));
            QVERIFY(fixture.press("settingsPageTurnRefreshStrength"));
            QTRY_VERIFY(fixture.visible("refreshStrengthStandard"));
            QVERIFY(capture(fixture,
                            screenshotVariant(preset, dark) + "-settings-refresh-strength"));
            QTRY_VERIFY(fixture.reveal(fixture.widget("refreshStrengthStrong")));
            QVERIFY(fixture.press("refreshStrengthStrong"));
            QTRY_VERIFY(!fixture.visible("refreshStrengthStrong"));
        }
        QVERIFY(fixture.press("settingsBack"));
        if (!fixture.visible("settingsDisplay"))
            QVERIFY(fixture.press("settingsBack"));
        QVERIFY(fixture.press("settingsDisplay"));
        if (option->isEnabled()) {
            QTRY_VERIFY(fixture.reveal(option));
            QVERIFY(fixture.press("settingsPageAnimations"));
            QVERIFY(option->isChecked());
            QVERIFY(fixture.press("settingsClose"));
            QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
            if (strength) {
                const auto settings = fixture.paths.preferences();
                QTRY_COMPARE(grayscale, QList<bool>{ true });
                QVERIFY(storage::readJson(settings).value("system_grayscale").toBool());
                QTRY_COMPARE(storage::readPreferences(settings)
                                     .object.value("page_turn_refresh_strength")
                                     .toString(),
                             QString("strong"));
                QCOMPARE(storage::readPreferences(settings)
                                 .object.value("screen_refresh")
                                 .toString(),
                         QString("manual"));
            }
            QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("readingMenuSettings"));
            QTRY_VERIFY(fixture.visible("settingsPageAnimations")
                        || fixture.visible("settingsRail"));
            if (!fixture.visible("settingsPageAnimations"))
                QVERIFY(fixture.press("settingsDisplay"));
            QTRY_VERIFY(fixture.visible("settingsPageAnimations"));
            QVERIFY(option->isChecked());
            if (strength) {
                QVERIFY(gray->isChecked());
                QTRY_VERIFY(fixture.reveal(gray));
                QVERIFY(fixture.press("settingsSystemGrayscale"));
                refreshAvailable = false;
                QVERIFY(fixture.press("settingsClose"));
                QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
                QVERIFY(fixture.press("readingPage"));
                QVERIFY(fixture.press("readingMenuSettings"));
                if (!fixture.visible("settingsPageAnimations"))
                    QVERIFY(fixture.press("settingsDisplay"));
                QTRY_VERIFY(frequency->isHidden() && strength->isHidden());
                QCOMPARE(grayscale, QList<bool>({ true, false }));
                QVERIFY(!gray->isChecked());
                QVERIFY(!storage::readJson(fixture.paths.preferences())
                                 .value("system_grayscale")
                                 .toBool());
            }
        } else {
            option->click();
            QVERIFY(!option->isChecked());
        }
    }
}

void checkImageViewer(int preset, bool dark, bool screenshots)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *view = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(page && view);
    const auto name = screenshotVariant(preset, dark);
    const auto position = fixture.state().value("page");
    const auto nativePosition = fixture.state().value("position");
    const auto imagePoint = page->image.rect().center();
    QVERIFY(pageImageAtPoint(page->image, imagePoint));
    const auto at = view->mapFromScene(
            page->mapTo(fixture.window.readerWindow(), imagePoint + QPoint(0, page->topHeight())));
    const auto openImage = [&](bool waitForHold = false) {
        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        if (!waitForHold)
            finishPageHold(page);
        const bool visible = QTest::qWaitFor([&] { return fixture.visible("imageViewer"); }, 2000);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        return visible;
    };
    QVERIFY(!pageSingleImage(page->image).isEmpty());
    QVERIFY(!fixture.visible("scrubberImage"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberImage"));
    QCOMPARE(qobject_cast<QPushButton *>(fixture.widget("scrubberImage"))->text(),
             strings::get("image.zoom_suggestion"));
    auto *image = fixture.widget("imageCanvas");
    QVERIFY(image);
    if (!screenshots && preset == 1 && !dark) {
        // Deliver the first preview while the same viewer awaits the second one.
        const auto first = holdEngine();
        auto releaseFirst = qScopeGuard([first] { first->release.release(); });
        QVERIFY(fixture.press("scrubberImage"));
        QTRY_VERIFY(fixture.visible("imageViewer"));
        QVERIFY(fixture.press("imageClose"));
        QTRY_VERIFY(!fixture.visible("imageViewer"));
        const auto second = holdEngine();
        const auto releaseSecond = qScopeGuard([second] { second->release.release(); });
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("scrubberImage"));
        QVERIFY(fixture.press("scrubberImage"));
        QTRY_VERIFY(fixture.visible("imageViewer"));
        first->release.release();
        releaseFirst.dismiss();
        QTRY_VERIFY(second->entered.load());
        QCoreApplication::processEvents();
        QVERIFY(!image->property("imageReady").toBool());
    } else {
        QVERIFY(fixture.press("scrubberImage"));
        QTRY_VERIFY(fixture.visible("imageViewer"));
    }
    QTRY_VERIFY(image->property("imageReady").toBool());
    QCOMPARE(image->property("imageSize").toSize(), QSize(600, 851));
    QCOMPARE(image->property("imageZoom").toDouble(), 1.0);
    // Check the printed cover, not only its dimensions or its paper colour.
    const auto pixels = image->grab().toImage();
    int darkPixels = 0;
    for (int y = pixels.height() / 4; y < pixels.height() / 2; ++y)
        for (int x = pixels.width() / 4; x < pixels.width() * 3 / 4; ++x) {
            const auto color = pixels.pixel(x, y);
            darkPixels += qRed(color) < 80 && qGreen(color) < 80 && qBlue(color) < 80;
        }
    QVERIFY2(darkPixels > 1000, "The image viewer lost the cover's printed content");
    auto *viewer = fixture.widget("imageViewer");
    auto *header = fixture.widget("imageHeader");
    auto *controls = fixture.widget("imageControls");
    auto *fit = qobject_cast<QPushButton *>(fixture.widget("imageFit"));
    auto *title = qobject_cast<QLabel *>(fixture.widget("imageTitle"));
    QVERIFY(viewer && header && controls && fit && title);
    QCOMPARE(title->text(), strings::get("image.title"));
    QCOMPARE(title->font().family(), ui::brandFont(ui::metrics::chrome::titleText).family());
    QCOMPARE(title->font().pixelSize(), int(ui::metrics::chrome::titleText));
    QVERIFY(!title->font().bold());
    QCOMPARE(title->alignment(), Qt::Alignment(Qt::AlignCenter));
    QVERIFY(qAbs(title->geometry().center().x() - header->rect().center().x()) <= 1);
    auto *zoomOut = fixture.widget("imageZoomOut");
    auto *zoomIn = fixture.widget("imageZoomIn");
    QVERIFY(!zoomOut->isEnabled());
    QVERIFY(zoomIn->isEnabled());
    QVERIFY(fit->text().isEmpty());
    QCOMPARE(fit->accessibleName(), strings::get("image.fit"));
    QCOMPARE(fit->x(), 0);
    QCOMPARE(fit->width(), zoomIn->width());
    QCOMPARE(zoomOut->geometry().right() + 1, zoomIn->x());
    QCOMPARE(zoomIn->geometry().right(), controls->width() - 1);
    const int rule = ui::metrics::control::border;
    for (const auto *name : { "imageZoomOut", "imageFit", "imageZoomIn" }) {
        const auto *button = fixture.widget(name);
        QCOMPARE(button->y(), rule);
        QCOMPARE(button->height(), controls->height() - rule);
    }
    const auto checkRules = [&] {
        QImage composed(viewer->size(), QImage::Format_RGB32);
        composed.fill(Qt::magenta);
        viewer->render(&composed);
        const auto ink = ui::themeColors(viewer).ink;
        for (int x = 0; x < composed.width(); ++x) {
            QCOMPARE(composed.pixelColor(x, header->geometry().bottom()), ink);
            QCOMPARE(composed.pixelColor(x, controls->y()), ink);
        }
    };
    checkRules();
    const auto fitPoint =
            view->mapFromScene(fit->mapTo(fixture.window.readerWindow(), fit->rect().center()));
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, fitPoint);
    QVERIFY(fit->isDown());
    const auto pressed = fit->grab().toImage();
    const auto ink = ui::themeColors(fit).ink;
    for (const auto &corner :
         { QPoint(2, 2), QPoint(pressed.width() - 3, 2), QPoint(2, pressed.height() - 3),
           QPoint(pressed.width() - 3, pressed.height() - 3) })
        QCOMPARE(pressed.pixelColor(corner), ink);
    checkRules();
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, fitPoint);
    QVERIFY(!fixture.visible("annotationPopover"));
    if (screenshots)
        QVERIFY(capture(fixture, name + "-image-viewer-fit"));
    QVERIFY(fixture.press("imageZoomIn"));
    QVERIFY(fixture.press("imageZoomIn"));
    QVERIFY(fixture.press("imageZoomIn"));
    QVERIFY(image->property("imageZoom").toDouble() > 1.9);
    const auto center = image->rect().center();
    QVERIFY(fixture.drag(image, center, center + QPoint(100, 100)));
    QVERIFY(image->property("imageOffset").toPointF().manhattanLength() > 50);
    QCOMPARE(image->property("imagePreviewOffset"), image->property("imageOffset"));
    if (screenshots)
        QVERIFY(capture(fixture, name + "-image-viewer-zoomed"));
    const auto enabledPlus = zoomIn->grab().toImage();
    for (int i = 0; i < 20 && zoomIn->isEnabled(); ++i)
        QVERIFY(fixture.press("imageZoomIn"));
    QCOMPARE(image->property("imageZoom").toDouble(), 8.0);
    QVERIFY(!zoomIn->isEnabled());
    QVERIFY(zoomOut->isEnabled());
    QVERIFY(zoomIn->grab().toImage() != enabledPlus);
    QVERIFY(fixture.press("imageZoomOut"));
    QVERIFY(zoomIn->isEnabled());
    fixture.window.readerWindow()->pageButton(1);
    QCOMPARE(fixture.state().value("page"), position);
    const auto rememberedZoom = image->property("imageZoom").toDouble();
    const auto rememberedOffset = image->property("imageOffset").toPointF();
    QVERIFY(fixture.press("imageClose"));
    QTRY_VERIFY(!fixture.visible("imageViewer"));
    // Exercise the real hold delay once per variant. Later holds set up other checks.
    QVERIFY(openImage(true));
    QTRY_VERIFY(image->property("imageReady").toBool());
    QCOMPARE(image->property("imageZoom").toDouble(), rememberedZoom);
    QVERIFY((image->property("imageOffset").toPointF() - rememberedOffset).manhattanLength() < 1);
    if (!screenshots) {
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(fixture.window.idle());
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        image = fixture.widget("imageCanvas");
        QVERIFY(page && image);
        QVERIFY(openImage());
        QTRY_VERIFY(image->property("imageReady").toBool());
        QCOMPARE(image->property("imageZoom").toDouble(), rememberedZoom);
        QVERIFY((image->property("imageOffset").toPointF() - rememberedOffset).manhattanLength()
                < 1);
    }
    QVERIFY(fixture.press("imageZoomOut"));
    QVERIFY(fixture.press("imageFit"));
    QCOMPARE(image->property("imageZoom").toDouble(), 1.0);
    QCOMPARE(image->property("imageOffset").toPointF(), QPointF());
    QVERIFY(!fixture.widget("imageZoomOut")->isEnabled());
    QVERIFY(fixture.widget("imageZoomIn")->isEnabled());
    QVERIFY(fixture.press("imageClose"));
    QTRY_VERIFY(!fixture.visible("imageViewer"));
    QCOMPARE(fixture.state().value("page"), position);
    QCOMPARE(fixture.state().value("position"), nativePosition);
    QVERIFY(!image->property("imageReady").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberImage"));
    QVERIFY(fixture.press("scrubberImageDismiss"));
    QVERIFY(!fixture.visible("scrubberImage"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(!fixture.visible("scrubberImage"));
    QVERIFY(fixture.press("readingPage"));
    // A bookmark jump to the cover offers both actions and preserves the return trip through the viewer.
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QVERIFY(fixture.turnPage(1));
    const auto returnPosition = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmark0"));
    QVERIFY(fixture.press("bookmark0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page"), position);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    auto *suggestion = fixture.widget("scrubberImage");
    auto *returnButton = fixture.widget("scrubberReturn");
    const int returnWidth = returnButton->sizeHint().width();
    const int actionsWidth = suggestion->sizeHint().width() + returnWidth
            + 2 * int(ui::metrics::scrubber::closeWidth) + 2 * int(ui::metrics::control::border)
            + 2 * int(ui::metrics::chrome::inset) + int(ui::metrics::scrubber::gap);
    const int spare = fixture.widget("pageScrubber")->width() - actionsWidth;
    const bool bothFit = spare >= 0;
    QCOMPARE(suggestion->isVisible(), bothFit);
    if (bothFit) {
        QVERIFY(suggestion->geometry().right() < returnButton->x());
        QVERIFY(suggestion->width() >= suggestion->sizeHint().width());
        QCOMPARE(returnButton->width(),
                 returnWidth + qMin(spare, int(ui::metrics::scrubber::padding)));
    } else {
        QCOMPARE(returnButton->width(), returnWidth + 2 * int(ui::metrics::scrubber::padding));
    }
    if (screenshots)
        QVERIFY(capture(fixture, name + "-image-viewer-entry"));
    if (bothFit)
        QVERIFY(fixture.press("scrubberImage"));
    else
        QVERIFY(openImage());
    QTRY_VERIFY(image->property("imageReady").toBool());
    QVERIFY(fixture.press("imageClose"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), returnPosition);
    QVERIFY(fixture.turnPage(-1));
    QTRY_COMPARE(fixture.state().value("page"), position);
    if (screenshots)
        return;
    auto *device = QTest::createTouchDevice();
    QVERIFY(openImage());
    QTRY_VERIFY(image->property("imageReady").toBool());
    QCOMPARE(image->property("imageZoom").toDouble(), 1.0);
    const auto mapTouch = [&](QPoint point) {
        return view->mapFromScene(image->mapTo(fixture.window.readerWindow(), point));
    };
    const auto touch = [&](QEvent::Type type, QEventPoint::State state,
                           const QList<QPoint> &positions) {
        QList<QEventPoint> points;
        for (int i = 0; i < positions.size(); ++i) {
            const auto local = mapTouch(positions[i]);
            QEventPoint point(i, state, local, view->viewport()->mapToGlobal(local));
            QMutableEventPoint::setPosition(point, local);
            points.append(point);
        }
        QTouchEvent event(type, device, Qt::NoModifier, points);
        QApplication::sendEvent(view->viewport(), &event);
    };
    touch(QEvent::TouchBegin, QEventPoint::Pressed,
          { center - QPoint(60, 0), center + QPoint(60, 0) });
    touch(QEvent::TouchUpdate, QEventPoint::Updated,
          { center - QPoint(120, 0), center + QPoint(120, 0) });
    QVERIFY(image->property("imageZoom").toDouble() > 1.9);
    touch(QEvent::TouchEnd, QEventPoint::Released,
          { center - QPoint(120, 0), center + QPoint(120, 0) });
    QCOMPARE(image->property("imagePreviewZoom"), image->property("imageZoom"));
    touch(QEvent::TouchBegin, QEventPoint::Pressed, { center });
    QElapsedTimer burst;
    burst.start();
    int previews = 0;
    auto shown = image->property("imagePreviewOffset");
    for (int i = 1; i <= 30; ++i) {
        touch(QEvent::TouchUpdate, QEventPoint::Updated, { center + QPoint(i * 2, i) });
        QTest::qWait(5);
        const auto next = image->property("imagePreviewOffset");
        previews += next != shown;
        shown = next;
    }
    QVERIFY(previews > 0);
    QVERIFY2(previews <= burst.elapsed() / 100 + 2,
             "Drag previews followed input faster than the throttle allows");
    const auto beforeRelease = image->property("imageOffset").toPointF();
    touch(QEvent::TouchEnd, QEventPoint::Released, { center + QPoint(75, 40) });
    QVERIFY(image->property("imageOffset").toPointF() != beforeRelease);
    QCOMPARE(image->property("imagePreviewOffset"), image->property("imageOffset"));
    const auto finished = image->property("imagePreviewOffset");
    QTest::qWait(120);
    QCOMPARE(image->property("imagePreviewOffset"), finished);
    QVERIFY(fixture.press("imageFit"));
    touch(QEvent::TouchBegin, QEventPoint::Pressed, { center });
    touch(QEvent::TouchEnd, QEventPoint::Released, { center });
    touch(QEvent::TouchBegin, QEventPoint::Pressed, { center });
    touch(QEvent::TouchEnd, QEventPoint::Released, { center });
    QCOMPARE(image->property("imageZoom").toDouble(), 2.0);
    QVERIFY(fixture.press("imageClose"));
    // A cover hold must also work while annotation mode is enabled.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(openImage());
    QTRY_VERIFY(image->property("imageReady").toBool());
    QTest::keyClick(fixture.widget("imageViewer"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("imageViewer"));
    QVERIFY(openImage());
    fixture.window.readerWindow()->sleepReader();
    QVERIFY(!fixture.visible("imageViewer"));
    QVERIFY(!image->property("imageReady").toBool());
    fixture.window.readerWindow()->prepareWake();
    fixture.window.readerWindow()->wakeReader();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto ornaments =
            QJsonDocument::fromJson(page->image.text("kobalt.image_regions").toUtf8()).array();
    QVERIFY(!ornaments.isEmpty());
    for (const auto &value : ornaments) {
        const auto r = value.toArray();
        const QRect bounds(r[0].toInt(), r[1].toInt(), r[2].toInt(), r[3].toInt());
        QVERIFY(!pageImageAtPoint(page->image, bounds.center()));
        const auto point = view->mapFromScene(page->mapTo(
                fixture.window.readerWindow(), bounds.center() + QPoint(0, page->topHeight())));
        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        // The hold timer compares event times, so a release this much later
        // completes the hold without waiting for the timer.
        QTest::lastMouseTimestamp += ui::metrics::lookup::holdMilliseconds + 50;
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCoreApplication::processEvents();
        QVERIFY(!fixture.visible("imageViewer"));
    }
    // A single-page image book still needs its floating action, even without page navigation.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    const auto files = test::publisherPackage(
            "en", "Single image",
            { { "text.xhtml",
                test::publisherHtml(
                        "<p style='margin:0'><img src='art.svg' style='width:70%;height:auto'/></p>") },
              { "art.svg",
                "<svg xmlns='http://www.w3.org/2000/svg' width='600' height='800'><rect width='600' height='800' fill='#d32f2f'/></svg>" } },
            "<itemref idref=\"text.xhtml\"/>");
    QVERIFY(writeBook(fixture.directory.path(), "single-image.epub", files));
    const int previousOpens = opened.count();
    fixture.window.openBook(fixture.directory.path() + "/single-image.epub");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), previousOpens + 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("pages").toInt(), 1);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberImage"));
    QVERIFY(fixture.widget("scrubberImage")->isEnabled());
    QVERIFY(fixture.press("scrubberImage"));
    image = fixture.widget("imageCanvas");
    QTRY_VERIFY(image->property("imageReady").toBool());
    const auto colorImage = image->grab().toImage();
    QCOMPARE(colorImage.pixelColor(colorImage.rect().center()), QColor("#d32f2f"));
}

void buttonMapping(Fixture &fixture, const QString &name, bool volume)
{
    const auto buttons = volume ? pageButtons::volume(3) : pageButtons::paging();
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[pageButtons::preferenceKey] = QJsonObject{ { "future_button", "future_action" } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsButtonControls"));
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-button-controls-settings"));
    QVERIFY(fixture.press("settingsButtonControls"));
    QTRY_VERIFY(fixture.visible("settingsButtonControlsPopup"));
    auto *entry = static_cast<ui::CaptionButton *>(fixture.widget("settingsButtonControls"));
    QCOMPARE(entry->text(), strings::get("buttons.hardware_title"));
    QCOMPARE(entry->caption(),
             (strings::get("buttons.previous") + " / " + strings::get("buttons.next")).toUpper());
    auto *modal = static_cast<ui::ModalOverlay *>(fixture.widget("settingsButtonControlsPopup"));
    QVERIFY(modal->rect().contains(modal->card()->geometry()));
    if (!name.isEmpty())
        capturePages(fixture, name + "-button-controls", "settingsButtonControlsPopup");
    auto *invert = qobject_cast<QCheckBox *>(fixture.widget("invertLandscapeButtons"));
    QCOMPARE(bool(invert), !volume);
    if (invert) {
        QVERIFY(!invert->isChecked());
        auto *upper = fixture.widget("buttonDiagram_page_upper");
        auto *lower = fixture.widget("buttonDiagram_page_lower");
        QVERIFY(upper && lower);
        const auto first = upper->geometry();
        const auto second = lower->geometry();
        const bool landscape = modal->width() > modal->height();
        QCOMPARE(first.center().y() == second.center().y(), landscape);
        invert->click();
        QCOMPARE(upper->geometry(), landscape ? second : first);
        QCOMPARE(lower->geometry(), landscape ? first : second);
    }
    const auto first = "buttonAction_" + buttons.first().id;
    QVERIFY(fixture.press(qPrintable(first)));
    QTRY_VERIFY(fixture.visible("buttonActionPopup"));
    auto *choices = dynamic_cast<ui::RadioList *>(fixture.widget("buttonActionChoices"));
    QVERIFY(choices);
    QCOMPARE(choices->options().size(), 3);
    QVERIFY(!fixture.widget("buttonChooseCancel"));
    auto *picker = static_cast<ui::ModalOverlay *>(fixture.widget("buttonActionPopup"));
    QVERIFY(picker->rect().contains(picker->card()->geometry()));
    QCOMPARE(picker->card()->width(),
             qMin<int>(ui::metrics::notice::cardWidth,
                       picker->width() - 2 * ui::metrics::notice::sideClearance));
    if (!name.isEmpty())
        capturePages(fixture, name + "-button-actions", "buttonActionPopup");
    QVERIFY(fixture.press("buttonChoose_none"));
    QTRY_VERIFY(!fixture.visible("buttonActionPopup"));
    QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget(qPrintable(first)))->caption(),
             strings::get("buttons.none").toUpper());
    auto *preview = qobject_cast<QLabel *>(
            fixture.widget(qPrintable("buttonPreview_" + buttons.first().id)));
    QVERIFY(preview);
    QCOMPARE(preview->text(), strings::get("buttons.none"));
    if (!name.isEmpty()) {
        auto *previous = fixture.widget("settingsButtonControlsPopupPrevious");
        while (previous && previous->isVisible() && previous->isEnabled())
            QVERIFY(fixture.click(previous));
        QVERIFY(modal->rect().contains(modal->card()->geometry()));
        capturePages(fixture, name + "-button-controls-none", "settingsButtonControlsPopup");
    }
    QVERIFY(fixture.press("settingsButtonControlsCancel"));
    QTRY_VERIFY(!fixture.widget("settingsButtonControlsPopup"));
    QVERIFY(!storage::readJson(fixture.paths.preferences())
                     .value(pageButtons::preferenceKey)
                     .toObject()
                     .contains(buttons.first().id));
    QVERIFY(fixture.press("settingsButtonControls"));
    if (!volume) {
        auto *restored = qobject_cast<QCheckBox *>(fixture.widget("invertLandscapeButtons"));
        QVERIFY(restored && !restored->isChecked());
    }
    QVERIFY(fixture.press(qPrintable("buttonDiagram_" + buttons.first().id)));
    QVERIFY(fixture.press("buttonChoose_none"));
    QVERIFY(fixture.press("settingsButtonControlsDone"));
    QVERIFY(!storage::readJson(fixture.paths.preferences())
                     .value(pageButtons::preferenceKey)
                     .toObject()
                     .contains(buttons.first().id));
    QTRY_COMPARE(entry->caption(),
                 (strings::get("buttons.none") + " / " + strings::get("buttons.next")).toUpper());
    QCOMPARE(storage::readJson(fixture.paths.preferences())
                     .value(pageButtons::preferenceKey)
                     .toObject()
                     .value("future_button")
                     .toString(),
             QString("future_action"));
    if (!volume && name.isEmpty()) {
        QTRY_VERIFY(!fixture.widget("settingsButtonControlsPopup"));
        QVERIFY(fixture.press("settingsButtonControls"));
        QVERIFY(fixture.press("invertLandscapeButtons"));
        QVERIFY(fixture.press("settingsButtonControlsDone"));
        QVERIFY(!storage::readJson(fixture.paths.preferences())
                         .value(pageButtons::preferenceKey)
                         .toObject()
                         .value(pageButtons::invertLandscapeKey)
                         .toBool());
        QTRY_VERIFY(!fixture.widget("settingsButtonControlsPopup"));
        QVERIFY(fixture.press("settingsButtonControls"));
        auto *saved = qobject_cast<QCheckBox *>(fixture.widget("invertLandscapeButtons"));
        QVERIFY(saved && saved->isChecked());
        QVERIFY(fixture.press("invertLandscapeButtons"));
        QVERIFY(fixture.press("settingsButtonControlsDone"));
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value(pageButtons::preferenceKey)
                         .toObject()
                         .value(buttons.first().id)
                         .toString(),
                 QString("none"));
}

void checkAndroidBrightness(int preset, bool dark, bool supportsWarmth, bool screenshots)
{
    struct State
    {
        int level = 40;
        int warmth = 30, savedWarmth = -1;
        bool system = true;
    };

    auto state = std::make_shared<State>();
    Fixture fixture(dark, false, false, true, false, false, [=](ReaderHostServices &services) {
        services.integrations.showNativeReaderOptions = false;
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [=](QWidget *) {
            return std::make_unique<android::Light>([=](int op, int type, int value) {
                if (type == 6 && supportsWarmth) {
                    switch (op) {
                    case 0:
                        return state->warmth;
                    case 1:
                        return 100;
                    case 2:
                        return state->warmth = value;
                    case 3:
                        return 1;
                    case 6:
                        state->savedWarmth = state->warmth;
                        return 1;
                    default:
                        return -1;
                    }
                }
                if (type != 7)
                    return -1;
                switch (op) {
                case 0:
                    return state->level;
                case 1:
                    return 100;
                case 2:
                    state->system = false;
                    return state->level = value;
                case 3:
                    return 1;
                case 4:
                    return state->system ? 1 : 0;
                case 5:
                case 7:
                    state->system = value;
                    return 1;
                case 6:
                    return 1;
                default:
                    return -1;
                }
            });
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && page->brightnessEdge);
    QCOMPARE(page->warmthEdge, supportsWarmth);
    if (!screenshots && supportsWarmth) {
        QVERIFY(page->lightStarted(true));
        page->lightChanged(.02);
        QCoreApplication::sendPostedEvents(fixture.window.readerWindow());
        QCOMPARE(state->warmth, 33);
        page->lightFinished(false);
        QCOMPARE(state->warmth, 30);
        QCOMPARE(state->savedWarmth, -1);
        QVERIFY(state->system);
    }
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLight"));
    QTRY_VERIFY(fixture.visible("lightPanel"));
    auto *option = qobject_cast<QCheckBox *>(fixture.widget("automaticBrightness"));
    QVERIFY(option && option->isVisible() && option->isChecked());
    QCOMPARE(option->text(), strings::get("light_panel.system_brightness"));
    QCOMPARE(fixture.visible("warmth"), supportsWarmth);
    QVERIFY(!fixture.visible("automaticWarmth"));
    auto *panel = fixture.widget("lightPanel");
    QVERIFY(fixture.window.readerWindow()->rect().contains(panel->geometry()));
    for (const char *name : { "brightness", "automaticBrightness", "lightDarkMode" }) {
        auto *widget = fixture.widget(name);
        QVERIFY(widget->visibleRegion().boundingRect().contains(widget->rect()));
    }
    const auto name = screenshotVariant(preset, dark);
    if (screenshots)
        QVERIFY(capture(fixture, name + "-android-brightness"));
    if (supportsWarmth) {
        auto *warmth = qobject_cast<QSlider *>(fixture.widget("warmth"));
        QVERIFY(warmth && warmth->visibleRegion().boundingRect().contains(warmth->rect()));
        QVERIFY(fixture.press("warmthMore"));
        QCOMPARE(state->savedWarmth, 31);
        QCOMPARE(warmth->value(), 31);
        if (!screenshots) {
            const int inset = ui::metrics::control::sliderInset;
            const int span = warmth->width() - 2 * inset;
            const int y = warmth->rect().center().y();
            const QPoint start(inset + qRound(span * .31), y);
            const QPoint end(inset + qRound(span * .34), y);
            QTest::mousePress(warmth, Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(warmth, end);
            QCOMPARE(state->warmth, 34);
            QCOMPARE(state->savedWarmth, 31);
            QTest::mouseRelease(warmth, Qt::LeftButton, Qt::NoModifier, end);
            QCOMPARE(state->savedWarmth, 34);
            QCOMPARE(warmth->value(), 34);
        }
        QCOMPARE(state->level, 40);
        QVERIFY(state->system && option->isChecked());
    }
    QVERIFY(fixture.press("brightnessMore"));
    QVERIFY(!state->system && state->level > 40);
    QVERIFY(!option->isChecked());
    QVERIFY(fixture.press("automaticBrightness"));
    QVERIFY(state->system && option->isChecked());
    QCOMPARE(state->warmth, supportsWarmth ? (screenshots ? 31 : 34) : 30);
    QVERIFY(fixture.press("navigationLight"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsEdgeLight"));
    auto *edge = qobject_cast<QCheckBox *>(fixture.widget("settingsEdgeLight"));
    QVERIFY(edge && edge->isEnabled());
    QCOMPARE(edge->text(),
             supportsWarmth ? strings::get("reader.edge_brightness_and_warmth")
                            : strings::get("reader.edge_brightness"));
    if (screenshots)
        capturePages(fixture, name + "-android-brightness-controls", "settingsOptions");
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(fixture.widget("settingsAutomaticBookOpening")->isHidden());
    QVERIFY(!fixture.widget("settingsSystemIntegrationHeading"));
    if (screenshots)
        capturePages(fixture, name + "-android-brightness-system", "settingsOptions");
}
} // namespace desktop_tests
