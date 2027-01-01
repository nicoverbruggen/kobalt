#include "ui/controls/loading.h"
#include "app/library/transfer_dialog.h"
#include "library/transfer_server.h"
#include "support/strings.h"
#include "app/reader/views/reading_page.h"
#include "render/page_content.h"
#include "suite.h"
#include "ui/style/metrics.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"
#include "hosts/pocketbook/launcher.h"

using namespace desktop_tests;

void ScreenshotTests::screens_data()
{
    screenshotVariants();
}

void ScreenshotTests::screens()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto device = screenshotDevice(preset);
    const auto name = device + ('-' + screenshotTheme(dark));
    // Onboarding is part of the Library and follows both themes.
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QTRY_VERIFY(start && start->library()->size() == librarySize(preset));
    QVERIFY(capture(fixture, name + "-library-empty"));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QCOMPARE(kobalt::ui::WidgetTheme::locallyDark(reader), dark);
    QVERIFY(hasText(reader->findChild<QWidget *>("readingPage")->grab().toImage()));
    QVERIFY(capture(fixture, name + "-cover"));
    // The cover is already laid out. Processing queued reader updates here
    // can replace a staged placeholder with the real cover before the grab.
    const auto captureImage = [&](const QString &suffix) {
        return capture(fixture, name + suffix, nullptr, CaptureTiming::CurrentFrame);
    };
    auto *page = static_cast<kobalt::ReadingPage *>(fixture.widget("readingPage"));
    const auto cover = page->image;
    auto content = kobalt::pageContent(cover);
    QVERIFY(!content.images.rectangles.isEmpty());
    content.placeholders = { { content.images.rectangles.first(), -1 } };
    page->image.fill(dark ? Qt::black : Qt::white);
    kobalt::setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(captureImage("-image-loading"));
    QCOMPARE(kobalt::pagePlaceholders(page->image), content.placeholders);
    QCOMPARE(page->imageRetryAt(content.placeholders.first().bounds.center()), -1);
    const auto point = content.placeholders.first().bounds.center() + QPoint(0, page->topHeight());
    auto *hold = page->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(hold);
    bool openedImage = false;
    const auto imageHeld = page->imageHeld;
    page->imageHeld = [&](QPoint) {
        openedImage = true;
        return true;
    };
    QTest::mousePress(page, Qt::LeftButton, Qt::NoModifier, point);
    QVERIFY(QMetaObject::invokeMethod(hold, "timeout", Qt::DirectConnection));
    QTest::mouseRelease(page, Qt::LeftButton, Qt::NoModifier, point);
    page->imageHeld = imageHeld;
    QVERIFY(!openedImage);
    content.placeholders.first().failedResource = 7;
    kobalt::setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(captureImage("-image-failed"));
    const auto area = content.placeholders.first().bounds;
    QCOMPARE(page->imageRetryAt(area.topLeft()), 7);
    QCOMPARE(page->imageRetryAt(area.center()), 7);
    QCOMPARE(page->imageRetryAt(area.bottomRight()), 7);

    // Check an illustration and a thumbnail narrower than the usual icon.
    const int side = qMin(int(kobalt::ui::metrics::reading::loadingIcon), area.height() / 8);
    const auto centre = area.center();
    QRect illustration(0, 0, qMin(area.width(), 4 * side), 3 * side);
    illustration.moveCenter(centre - QPoint(0, 2 * side));
    QRect thumbnail(0, 0, side, side * 3 / 4);
    thumbnail.moveCenter(centre + QPoint(0, side));
    QVERIFY(area.contains(illustration));
    QVERIFY(area.contains(thumbnail));
    content.placeholders = { { illustration, -1 }, { thumbnail, -1 } };
    kobalt::setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(captureImage("-image-loading-small"));
    QCOMPARE(page->imageRetryAt(thumbnail.center()), -1);
    content.placeholders = { { illustration, 7 }, { thumbnail, 8 } };
    kobalt::setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(captureImage("-image-failed-small"));
    QCOMPARE(page->imageRetryAt(illustration.topLeft()), 7);
    QCOMPARE(page->imageRetryAt(illustration.center()), 7);
    QCOMPARE(page->imageRetryAt(thumbnail.topLeft()), 8);
    QCOMPARE(page->imageRetryAt(thumbnail.bottomRight()), 8);
    QCOMPARE(page->imageRetryAt(centre), -1);
    page->image = cover;
    page->refreshContent();
    openPrologueBody(fixture);
    QVERIFY(capture(fixture, name + "-reading"));
    tour(fixture, name, true);
    if (QTest::currentTestFailed())
        return;
    reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(!fixture.visible("bookmarkList"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsKosync"));
    QVERIFY(fixture.press("kosyncPassword"));
    QTRY_VERIFY(fixture.visible("kosyncInput"));
    auto *input = reader->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input);
    input->setText("sample-password");
    QVERIFY(capture(fixture, name + "-kosync-password-masked"));
    QVERIFY(fixture.press("kosyncPasswordReveal"));
    QCOMPARE(input->echoMode(), QLineEdit::Normal);
    QVERIFY(capture(fixture, name + "-kosync-password-shown"));
    // The field's own style sheet must not paint over its fill and border.
    const auto field = input->grab().toImage();
    const auto paper = ui::themeColors(dark).paper;
    QCOMPARE(field.pixelColor(field.width() - 8, 8), paper);
    QVERIFY(field.pixelColor(field.width() / 2, 0) != paper);
    QVERIFY(fixture.press("kosyncEditCancel"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    captureReturnPressed(fixture, name);
}

void ScreenshotTests::libraryTransfer_data()
{
    screenshotVariants();
}

void ScreenshotTests::libraryTransfer()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *parent = start->library();
    QTRY_COMPARE(parent->size(), librarySize(preset));
    const auto name = screenshotDevice(preset) + '-' + screenshotTheme(dark);
    library::Index index;
    library::LibraryView view(index, {}, parent, "/mnt/onboard");
    view.setGeometry(parent->rect());
    view.setDark(dark);
    view.createSettings = parent->createSettings;
    view.exitApp = [] { };
    view.transfer.show = [](QWidget *owner) {
        auto *dialog = new library::TransferDialog(owner, false);
        library::TransferStatus state;
        state.url = "http://192.0.2.42:8080";
        state.qrUrl = state.url + "/#0123456789abcdef0123456789abcdef";
        state.code = "0482";
        dialog->updateStatus(state);
        dialog->show();
        return dialog;
    };
    view.show();
    view.findChild<QPushButton *>("libraryMore")->click();
    auto *entry = view.findChild<QPushButton *>("libraryMoreTransfer");
    QVERIFY(entry && entry->isVisible());
    QVERIFY(capture(fixture, name + "-library-transfer-entry"));
    entry->click();
    QVERIFY(view.findChild<QWidget *>("transferBooks")->isVisible());
    QVERIFY(capture(fixture, name + "-library-transfer"));
}

void ScreenshotTests::librarySettings_data()
{
    screenshotVariants();
}

void ScreenshotTests::librarySettings()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    int requests = 0;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.diagnostics.applyBooxRefresh = [&] { ++requests; };
    });
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://127.0.0.1" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", false } }));
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *view = start->library();
    QTRY_COMPARE(view->size(), librarySize(preset));
    const auto prefix = screenshotDevice(preset) + '-' + screenshotTheme(dark);
    view->findChild<QPushButton *>("libraryMore")->click();
    auto *entry = view->findChild<QPushButton *>("libraryMoreSettings");
    QVERIFY(entry);
    if (!entry->isVisible())
        view->pageButton(1);
    QTRY_VERIFY(entry->isVisible());
    QVERIFY(capture(fixture, prefix + "-library-settings-entry"));
    entry->click();
    auto *settings = view->findChild<QWidget *>("librarySettings");
    QTRY_VERIFY(settings && settings->isVisible());
    auto *hint = settings->findChild<QWidget *>("librarySettingsHint");
    QVERIFY(hint && hint->isVisible());
    QCOMPARE(hint->mapTo(settings, QPoint(0, hint->height())).y(), settings->height());
    const auto labels = hint->findChildren<QLabel *>();
    QCOMPARE(labels.size(), 2);
    const auto content = labels.first()->geometry().united(labels.last()->geometry());
    QVERIFY(qAbs(content.center().x() - hint->rect().center().x()) <= 1);
    QVERIFY(capture(fixture, prefix + "-library-settings"));
    auto *defaults = settings->findChild<QPushButton *>("settingsDefaults");
    QVERIFY(defaults && defaults->isVisible());
    defaults->click();
    QVERIFY(capture(fixture, prefix + "-library-settings-defaults"));
    auto *back = settings->findChild<QPushButton *>("settingsBack");
    if (back->isVisible())
        back->click();
    auto *system = settings->findChild<QPushButton *>("settingsSystem");
    QVERIFY(system && system->isVisible());
    system->click();
    QVERIFY(capture(fixture, prefix + "-library-settings-system"));
    auto *refresh = settings->findChild<QPushButton *>("settingsSystemBooxRefresh");
    QVERIFY(refresh);
    refresh->click();
    auto *cancelBoox = settings->findChild<QAbstractButton *>("booxRefreshCancel");
    QTRY_VERIFY(cancelBoox && cancelBoox->isVisible());
    QVERIFY(capture(fixture, prefix + "-library-settings-boox"));
    cancelBoox->click();
    QTRY_VERIFY(!settings->findChild<QAbstractButton *>("booxRefreshCancel"));
    QCOMPARE(requests, 0);
    auto *sleepRow = settings->findChild<QPushButton *>("settingsSleepScreen");
    QVERIFY(sleepRow && sleepRow->isEnabled());
    sleepRow->click();
    auto *gallery = settings->findChild<QWidget *>("sleepGallery");
    QTRY_VERIFY(gallery && gallery->isVisible());
    QVERIFY(capture(fixture, prefix + "-library-settings-sleep"));
    QVERIFY(start->dismissModal());
    if (back->isVisible())
        back->click();
    auto *sync = settings->findChild<QPushButton *>("settingsKosync");
    QVERIFY(sync && sync->isEnabled());
    sync->click();
    QVERIFY(capture(fixture, prefix + "-library-settings-sync"));
    if (back->isVisible())
        back->click();
    system->click();
    refresh->click();
    auto *confirmBoox = settings->findChild<QAbstractButton *>("booxRefreshConfirm");
    QTRY_VERIFY(confirmBoox && confirmBoox->isVisible());
    confirmBoox->click();
    QTRY_COMPARE(requests, 1);
    QVERIFY(!fixture.window.readerWindow());
}

// Captures the Library About screen without creating a reader or opening a book.
void ScreenshotTests::libraryAbout_data()
{
    screenshotVariants();
}

void ScreenshotTests::otaTrial_data()
{
    screenshotVariants();
}

static void captureAbout(int preset, bool dark, bool trial)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *view = start->library();
    QTRY_COMPARE(view->size(), librarySize(preset));
    view->updatePreference.trial = trial;
    view->findChild<QPushButton *>("libraryMore")->click();
    auto *entry = view->findChild<QPushButton *>("libraryMoreSettings");
    QVERIFY(entry);
    if (!entry->isVisible())
        view->pageButton(1);
    QTRY_VERIFY(entry->isVisible());
    entry->click();
    auto *tab = view->findChild<QPushButton *>("settingsAbout");
    QVERIFY(tab);
    tab->click();
    QTRY_VERIFY(view->findChild<QWidget *>("about")->isVisible());
    QVERIFY(!fixture.window.readerWindow());
    const auto prefix = screenshotDevice(preset) + '-' + screenshotTheme(dark);
    const auto name = prefix + (trial ? "-library-about-trial" : "-library-about");
    auto *next = view->findChild<QPushButton *>("settingsOptionsNext");
    auto *counter = view->findChild<QLabel *>("settingsOptionsPage");
    QVERIFY(next && counter);
    for (int page = 1; page <= 20; ++page) {
        QVERIFY(capture(fixture, name + (page == 1 ? QString() : '-' + QString::number(page))));
        if (!next->isVisible() || !next->isEnabled())
            break;
        QVERIFY(page < 20);
        const auto previous = counter->text();
        next->click();
        QTRY_VERIFY(counter->text() != previous);
    }
    if (trial) {
        auto *manage = view->findChild<QPushButton *>("manageUpdates");
        QVERIFY(manage);
        manage->click();
        auto *row = view->findChild<QPushButton *>("trialChannel");
        QTRY_VERIFY(row && row->isVisible());
        QVERIFY(capture(fixture, prefix + "-updates-trial"));
        return;
    }
    view->findChild<QPushButton *>("openAcknowledgments")->click();
    auto *first = view->findChild<QPushButton *>("acknowledgment0");
    QTRY_VERIFY(first && first->isVisible() && first->updatesEnabled());
    QVERIFY(capture(fixture,
                    screenshotDevice(preset) + '-' + screenshotTheme(dark)
                            + "-library-acknowledgments"));
    first->click();
    auto *license = view->findChild<QWidget *>("licenseText");
    QTRY_VERIFY(license && license->isVisible() && license->updatesEnabled());
    QVERIFY(capture(fixture,
                    screenshotDevice(preset) + '-' + screenshotTheme(dark) + "-library-license"));
}

void ScreenshotTests::libraryAbout()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    captureAbout(preset, dark, false);
}

// Capture the shared About and update controls with a fixed Trial channel.
void ScreenshotTests::otaTrial()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    captureAbout(preset, dark, true);
}

void ScreenshotTests::pocketbookIntegration_data()
{
    screenshotVariants();
}

void ScreenshotTests::pocketbookIntegration()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->size() == librarySize(preset));
    const auto name = screenshotVariant(preset, dark) + "-pocketbook-";
    library::Index index;
    library::LibraryView pocketbookLibrary(index, {}, view, "/mnt/ext1/books");
    pocketbookLibrary.setDark(dark);
    pocketbookLibrary.setGeometry(view->rect());
    pocketbookLibrary.exitApp = [] { };
    pocketbookLibrary.exitToHome = true;
    pocketbookLibrary.show();
    QWidget page(view);
    page.setGeometry(view->rect());
    page.setAutoFillBackground(true);
    QPointer<pocketbook::Integration> notice;
    pocketbookLibrary.openPocketBookIntegration = [&] {
        page.show();
        page.raise();
        notice = new pocketbook::Integration(&page, &pocketbookLibrary, { true, true });
        notice->show();
    };
    pocketbookLibrary.findChild<QPushButton *>("libraryMore")->click();
    auto *entry = pocketbookLibrary.findChild<QPushButton *>("libraryPocketBookIntegration");
    QVERIFY(entry && entry->isVisible());
    auto *home = pocketbookLibrary.findChild<QPushButton *>("libraryMoreExit");
    QVERIFY(home && home->isVisible());
    QCOMPARE(home->text(), strings::get("reader.home"));
    QVERIFY(capture(fixture, name + "menu"));
    entry->click();
    QTRY_VERIFY(notice && notice->isVisible());
    QVERIFY(notice->choices().automatic && notice->choices().showLibrary);
    auto *libraryHint = notice->findChild<QLabel *>("pocketbookChangeIntegrationHint");
    QVERIFY(libraryHint);
    QCOMPARE(libraryHint->text(), strings::get("pocketbook.change_library"));
    QVERIFY(capture(fixture, name + "integration"));
    delete notice;
    {
        int trials = 0, transfers = 0, settings = 0, exits = 0;
        pocketbook::Launcher launcher(
                &page, &pocketbookLibrary, [&] { ++trials; }, [&] { ++transfers; },
                [&] { ++settings; }, [&] { ++exits; });
        launcher.setGeometry(page.rect());
        launcher.show();
        launcher.raise();
        auto *menu = launcher.findChild<QWidget *>("modalBackdrop");
        QVERIFY(menu);
        auto *transfer = launcher.findChild<QPushButton *>("pocketbookTransfer");
        QVERIFY(transfer && transfer->isVisible() && transfer->isEnabled());
        QVERIFY(capture(fixture, name + "launcher"));
        transfer->click();
        QCOMPARE(transfers, 1);
        launcher.findChild<QPushButton *>("pocketbookTryLibrary")->click();
        launcher.findChild<QPushButton *>("pocketbookIntegration")->click();
        QCOMPARE(trials, 1);
        QCOMPARE(settings, 1);
        QCOMPARE(exits, 0);
        launcher.findChild<QPushButton *>("pocketbookExit")->click();
        QCOMPARE(exits, 1);
        QTest::keyClick(menu, Qt::Key_Escape);
        QCOMPARE(exits, 2);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
        QCOMPARE(exits, 3);
    }
    pocketbook::Integration firstLaunch(&page, &pocketbookLibrary, { false, false });
    firstLaunch.show();
    auto *defaultReader = firstLaunch.findChild<QCheckBox *>("pocketbookDefaultReader");
    auto *showLibrary = firstLaunch.findChild<QCheckBox *>("pocketbookShowLibrary");
    QVERIFY(defaultReader && showLibrary && !defaultReader->isChecked()
            && !showLibrary->isChecked());
    auto *hint = firstLaunch.findChild<QLabel *>("pocketbookChangeIntegrationHint");
    QVERIFY(hint && firstLaunch.apply->isEnabled());
    QVERIFY(capture(fixture, name + "setup"));
    defaultReader->click();
    QVERIFY(defaultReader->isChecked() && !showLibrary->isChecked());
    QCOMPARE(hint->text(), strings::get("pocketbook.change_default"));
    QCOMPARE(firstLaunch.apply->text(), strings::get("pocketbook.finish"));
    QVERIFY(capture(fixture, name + "default-reader"));
    showLibrary->click();
    QVERIFY(firstLaunch.choices().automatic && firstLaunch.choices().showLibrary);
    QCOMPARE(hint->text(), strings::get("pocketbook.change_library"));
    QCOMPARE(firstLaunch.apply->text(), strings::get("pocketbook.continue"));
    defaultReader->click();
    QVERIFY(!firstLaunch.choices().automatic && firstLaunch.choices().showLibrary);
    showLibrary->click();
    QVERIFY(!firstLaunch.choices().automatic && !firstLaunch.choices().showLibrary);
    QVERIFY(firstLaunch.apply->isEnabled());
    pocketbook::Integration configured(&page, &pocketbookLibrary, { true, false });
    QVERIFY(configured.choices().automatic && !configured.choices().showLibrary);
}

void ScreenshotTests::library_data()
{
    screenshotVariants();
}

void ScreenshotTests::library()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto device = screenshotDevice(preset);
    const auto name = device + ('-' + screenshotTheme(dark)) + "-library";
    captureBook = { { "title", "Library fixtures" },
                    { "fixture", "invented books, authors and generated covers" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    {
        Fixture fixture(dark);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto *start = fixture.window.findChild<shell::StartScreen *>();
        auto *view = start->library();
        auto *canvas = start->libraryCanvas();
        // The portrait phone's Library starts below its camera band.
        QTRY_VERIFY(view->isVisible()
                    && view->geometry().bottomRight() + QPoint(1, 1)
                            == canvas->sceneRect().bottomRight().toPoint()
                    && view->width() > 600);
        view->findChild<QPushButton *>("libraryMore")->click();
        view->findChild<QPushButton *>("libraryMoreFolders")->click();
        QTRY_VERIFY(view->findChild<QWidget *>("libraryFolders")->isVisible());
        QVERIFY(capture(fixture, name + "-folders-empty"));
    }
    for (const bool reading : { true, false }) {
        Fixture fixture(dark, false, true, reading);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto *start = fixture.window.findChild<shell::StartScreen *>();
        QVERIFY(start);
        start->showLibrary();
        auto *view = start->library();
        // The preset applies on a short timer; wait until the library has the reader's size.
        auto *canvas = start->libraryCanvas();
        // The portrait phone's Library starts below its camera band.
        QTRY_VERIFY(view->isVisible()
                    && view->geometry().bottomRight() + QPoint(1, 1)
                            == canvas->sceneRect().bottomRight().toPoint()
                    && view->width() > 600);
        // The window starts a scan of the fixture library, and its progress
        // would show in the toolbar.
        QTRY_VERIFY_WITH_TIMEOUT(!view->isScanning(), 10000);
        // The library opens as a cover grid.
        QVERIFY(capture(fixture, name + (reading ? "-grid" : "-grid-new")));
        const auto press = [view](const char *control) {
            auto *button = view->findChild<QAbstractButton *>(control);
            QTRY_VERIFY2(button && button->isVisible() && button->isEnabled(), control);
            button->click();
        };
        const auto bookMenu = [view] {
            auto *pages = view->findChild<QWidget *>("libraryPages");
            const QPoint point(pages->width() / 8, pages->height() / 8);
            QContextMenuEvent menu(QContextMenuEvent::Mouse, point, pages->mapToGlobal(point));
            QApplication::sendEvent(pages, &menu);
            QVERIFY(view->findChild<QWidget *>("libraryBookMenu"));
        };
        if (reading) {
            int applied = 0;
            const auto apply = [&] { ++applied; };
            QVERIFY(view->offerBooxRefresh(apply));
            QVERIFY(!view->offerBooxRefresh(apply));
            QVERIFY(capture(fixture, name + "-boox-refresh"));
            press("libraryChoiceCancel");
            QCOMPARE(applied, 0);
            QTRY_VERIFY(!view->findChild<QWidget *>("libraryChoiceConfirm"));
            QVERIFY(view->offerBooxRefresh(apply));
            press("libraryChoiceConfirm");
            QCOMPARE(applied, 1);
            // A pressed cover gets its frame. Releasing on paper opens nothing.
            auto *pages = view->findChild<QWidget *>("libraryPages");
            QVERIFY(pages);
            const QPoint book(pages->width() / 8, pages->height() / 8);
            QTest::mousePress(pages, Qt::LeftButton, Qt::NoModifier, book);
            QVERIFY(capture(fixture, name + "-pressed"));
            QTest::mouseRelease(pages, Qt::LeftButton, Qt::NoModifier,
                                QPoint(pages->width() - 2, pages->height() - 2));
            // The book's menu, opened at once with a secondary click rather than a timed hold.
            QContextMenuEvent menu(QContextMenuEvent::Mouse, book, pages->mapToGlobal(book));
            QApplication::sendEvent(pages, &menu);
            QVERIFY(view->findChild<QWidget *>("libraryBookMenu"));
            QVERIFY(capture(fixture, name + "-book-menu"));
            press("libraryBookMenuRemove");
            QTRY_VERIFY(view->findChild<QPushButton *>("libraryRemoveCancel")->isVisible());
            QVERIFY(capture(fixture, name + "-remove-confirmation"));
            press("libraryRemoveCancel");
        } else {
            bookMenu();
            QVERIFY(capture(fixture, name + "-new-book-menu"));
            QVERIFY(view->dismiss());
        }
        // Home shows only the books in progress, or a note when there are none.
        press("libraryViewHome");
        QVERIFY(capture(fixture, name + (reading ? "-home" : "-home-empty")));
        if (!reading)
            continue;
        bookMenu();
        QVERIFY(capture(fixture, name + "-reading-book-menu"));
        QVERIFY(view->dismiss());
        press("libraryViewList");
        QVERIFY(capture(fixture, name + "-list"));
        press("libraryNext");
        QVERIFY(capture(fixture, name + "-list-next"));
        press("libraryPrevious");
        press("librarySearch");
        auto *query = view->findChild<QLineEdit *>("librarySearchQuery");
        QVERIFY(query && query->isVisible());
        query->setText("Neralis");
        QVERIFY(capture(fixture, name + "-search-results"));
        query->setText("No matching invented book");
        QVERIFY(capture(fixture, name + "-search-empty"));
        press("libraryCloseSearch");
        press("librarySort");
        QVERIFY(capture(fixture, name + "-sort"));
        auto *bySeries = view->findChild<QAbstractButton *>("librarySortSeries");
        QVERIFY(bySeries);
        bySeries->click();
        QVERIFY(capture(fixture, name + "-list-series"));
        press("libraryViewGrid");
        press("librarySort");
        QVERIFY(capture(fixture, name + "-grid-sort"));
        press("libraryCoverSmall");
        QVERIFY(capture(fixture, name + "-grid-small"));
        press("librarySort");
        press("libraryCoverLarge");
        QVERIFY(capture(fixture, name + "-grid-large"));
        press("libraryPrevious"); // The pager wraps from the first page to the last.
        QVERIFY(capture(fixture, name + "-grid-last"));
        press("libraryMore");
        QVERIFY(capture(fixture, name + "-more"));
        press("libraryMoreFolders");
        QTRY_VERIFY(view->findChild<QWidget *>("libraryFolders")->isVisible());
        QVERIFY(capture(fixture, name + "-folders"));
        press("libraryFoldersBack");
        view->setScanning(true, 17);
        auto *progress = dynamic_cast<ui::LoadingIndicator *>(
                view->findChild<QWidget *>("libraryScanProgress"));
        QVERIFY(progress);
        // On the narrowest preset, the caption takes the squares' place.
        // At 125% the six-inch still fits both.
        QTRY_VERIFY(progress->isRunning());
        QCOMPARE(progress->isVisible(), preset != 3);
        // Capture the same revealed animation frame on every run.
        auto *timer = progress->findChild<QTimer *>();
        QVERIFY(timer);
        progress->start(0);
        timer->stop();
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        timer->stop();
        QVERIFY(capture(fixture, name + "-scanning"));
        view->setScanning(false, 17);
        start->showLibraryError("This EPUB could not be opened. Choose another book or try again.");
        QTRY_VERIFY(view->findChild<QPushButton *>("libraryNoticeOk")->isVisible());
        QVERIFY(capture(fixture, name + "-opening-error"));
    }
}
