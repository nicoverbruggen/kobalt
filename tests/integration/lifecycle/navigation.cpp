#include "ui/controls/page_scrubber.h"
#include "suite.h"
#include "fixture.h"
#include "platform/api/reader_refresh.h"

using namespace lifecycle;

void ReaderLifecycleTests::popupAfterRefresh_data()
{
    QTest::addColumn<QStringList>("controls");
    QTest::addColumn<QString>("targetName");
    QTest::newRow("replace-custom")
            << QStringList{ "navigationLayout", "headerFooter", "headerFooterProgressBar_top" }
            << "keepCustomLayout";
    QTest::newRow("contents-menu")
            << QStringList{ "navigationChapters", "contentsMore" } << "contentsShowPrinted";
    QTest::newRow("printed-page") << QStringList{ "navigationChapters", "contentsMore",
                                                  "contentsShowPrinted" }
                                  << "printedPageCancel";
    QTest::newRow("chapter-actions") << QStringList{ "navigationChapters" } << "markStart";
    QTest::newRow("shutdown") << QStringList{ "navigationChapters" } << "shutdownNotice";
}

// A session update must leave the open popup in front of the sheet or chapter list.
void ReaderLifecycleTests::popupAfterRefresh()
{
    QFETCH(QStringList, controls);
    QFETCH(QString, targetName);
    QTemporaryDir directory;
    auto files = test::engineBook(false, 3, 12);
    files["OEBPS/toc.ncx"].replace(
            "</ncx>",
            "<pageList><pageTarget type='normal' value='42'><navLabel><text>42</text></navLabel>"
            "<content src='c2.xhtml#kobo.10.1'/></pageTarget></pageList></ncx>");
    QVERIFY(test::writeBook(directory.path(), "printed.epub", files));
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            QJsonObject{ { "header_footer", "default" },
                         { "header_footer_custom", QJsonObject{ { "top_left", "title" } } } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("printed.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, reader->rect().center()));
    for (const auto &name : controls)
        QVERIFY2(click(canvas, reader->findChild<QWidget *>(name)), qPrintable(name));
    if (targetName == "markStart") {
        auto *row = reader->findChild<QWidget *>("chapter1");
        QVERIFY(row);
        QTest::mousePress(row, Qt::LeftButton);
        QTRY_VERIFY(panelVisible(reader, "chapterActions"));
        QTest::mouseRelease(row, Qt::LeftButton);
    }

    if (targetName == "shutdownNotice")
        reader->showShutdownNotice(false);
    auto *control = reader->findChild<QWidget *>(targetName);
    QVERIFY(control && control->isVisible());
    const auto hit = [&] {
        return reader->childAt(control->mapTo(reader, control->rect().center()));
    };
    const auto onControl = [&](QWidget *target) {
        return target == control || (target && control->isAncestorOf(target));
    };
    QVERIFY(onControl(hit()));
    QVERIFY(host.session()->updated);
    host.session()->updated();
    auto *target = hit();
    QVERIFY2(onControl(target), target ? qPrintable(target->objectName()) : "No hit");
}

// Only the opening bars can cross an illustration with a partial refresh.
void ReaderLifecycleTests::menuOverIllustration()
{
    QTemporaryDir directory;
    QVERIFY(test::writeBook(directory.path(), "illustrated.epub", test::engineBook(true)));
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("illustrated.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(!pageTextOnly(host.session()->image()));
    QVERIFY(!pageContent(host.session()->image()).images.rectangles.isEmpty());
    QVERIFY(!platform::controlsRefresh(reader).plain);

    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(platform::controlsRefresh(reader).opening);
    QTRY_VERIFY(platform::controlsRefresh(reader).plain);
    // The Kobo adapter consumes the opening hint on the first flush.
    platform::setControlsOpening(reader, false);
    reader->update();
    QTRY_VERIFY(!platform::controlsRefresh(reader).plain);
}

void ReaderLifecycleTests::navigationDismissalWaitsForPanel_data()
{
    QTest::addColumn<QString>("tabName");
    QTest::addColumn<QString>("panelName");
    QTest::addColumn<bool>("edit");
    QTest::addColumn<QString>("closeControl");
    QTest::newRow("chapters-tab") << "navigationChapters" << "choices" << false
                                  << "navigationChapters";
    QTest::newRow("chapters-close")
            << "navigationChapters" << "choices" << false << "contentsClose";
    QTest::newRow("stats") << "navigationStats" << "chapterGraph" << false << "navigationStats";
    QTest::newRow("text") << "navigationText" << "readingMenuPanel" << false << "navigationText";
    QTest::newRow("layout") << "navigationLayout" << "readingMenuPanel" << false
                            << "navigationLayout";
    QTest::newRow("edited-text") << "navigationText" << "readingMenuPanel" << true
                                 << "navigationText";
}

// Publishes dismissal only after the panel closes, including an applied appearance edit.
void ReaderLifecycleTests::navigationDismissalWaitsForPanel()
{
    QFETCH(QString, tabName);
    QFETCH(QString, panelName);
    QFETCH(bool, edit);
    QFETCH(QString, closeControl);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *tab = host.window()->findChild<QPushButton *>(tabName);
    auto *panel = host.window()->findChild<QWidget *>(panelName);
    QVERIFY(tab);
    QVERIFY(panel);
    // Switching from another panel must not request a dismissal refresh.
    auto *other = host.window()->findChild<QPushButton *>(
            tabName == "navigationStats" ? "navigationChapters" : "navigationStats");
    QVERIFY(other);
    QVERIFY(click(canvas, other));
    QTRY_VERIFY(other->isChecked());
    QVERIFY(click(canvas, tab));
    QTRY_VERIFY(panel->isVisible() && tab->isChecked());
    QVERIFY(!platform::controlsRefresh(host.window()).navigationDismissal);
    if (edit) {
        auto *larger = sizeStep(host);
        QVERIFY(larger);
        QTRY_VERIFY(larger->isVisible() && larger->isEnabled());
        QVERIFY(click(canvas, larger));
        QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                    && !inspectReader(host)["preview_busy"].toBool());
    }

    struct DismissalProbe : QObject
    {
        QWidget *panel = nullptr;
        QPushButton *tab = nullptr;
        bool premature = false;
        int publications = 0;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (platform::RefreshHintChange::is(event, platform::RefreshHint::NavigationDismissal)
                && platform::controlsRefresh(static_cast<QWidget *>(object)).navigationDismissal) {
                ++publications;
                premature |= panel->isVisible() || tab->isChecked();
            }
            return false;
        }
    } probe;

    probe.panel = panel;
    probe.tab = tab;
    host.window()->installEventFilter(&probe);
    auto *close = host.window()->findChild<QPushButton *>(closeControl);
    QVERIFY(close);
    QVERIFY(click(canvas, close));
    QTRY_VERIFY(!panel->isVisible() && !tab->isChecked() && !host.session()->busy());
    QTRY_COMPARE(probe.publications, 1);
    QVERIFY(!probe.premature);
    // The desktop has no Kobo adapter to consume the one-shot hint.
    platform::setNavigationDismissal(host.window(), false);
    QEvent update(QEvent::UpdateRequest);
    QCoreApplication::sendEvent(host.window(), &update);
    QVERIFY(!platform::controlsRefresh(host.window()).navigationDismissal);
    QCOMPARE(probe.publications, 1);
}

void ReaderLifecycleTests::uneditedPanelTransitions_data()
{
    QTest::addColumn<QString>("start");
    QTest::newRow("text") << "navigationText";
    QTest::newRow("layout") << "navigationLayout";
    QTest::newRow("stats") << "navigationStats";
    QTest::newRow("chapters") << "navigationChapters";
}

void ReaderLifecycleTests::uneditedPanelTransitions()
{
    QFETCH(QString, start);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *toolbar = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    QVERIFY(page);
    QVERIFY(toolbar);
    if (start == "navigationStats") {
        auto *position = host.window()->findChild<QLabel *>("graphChapterPosition");
        QVERIFY(position);
        const auto hiddenText = position->text();
        const auto previousPosition = host.session()->state().value("position");
        const bool rtl = host.session()->state().value("page_progression_rtl").toBool();
        QVERIFY(clickAt(canvas,
                        page->mapTo(canvas.surface(),
                                    QPoint(rtl ? page->width() / 6 : page->width() * 5 / 6,
                                           page->height() / 2))));
        QTRY_VERIFY(!host.session()->busy()
                    && host.session()->state().value("position") != previousPosition);
        QCoreApplication::processEvents();
        QCOMPARE(position->text(), hiddenText);
    }
    const auto image = page->image.cacheKey();
    const auto panelState = [&] {
        auto state = host.session()->state();
        // Background estimates update page counts and progress without drawing a page.
        for (const auto *key :
             { "cached_pages", "page_estimate", "book_fraction", "main_text_first",
               "main_text_last", "rough_page", "rough_pages", "rough_item_page", "rough_item_pages",
               "rough_pages_estimated", "rough_item_pages_estimated", "whole_book_ready",
               "whole_book_failed", "whole_book_memory_limited" })
            state.remove(QLatin1String(key));
        return state;
    };
    const auto state = panelState();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(toolbar->isVisible());

    const QStringList tabs = { "navigationText", "navigationLayout", "navigationLight",
                               "navigationStats", "navigationChapters" };
    const QStringList panels = { "readingMenuPanel", "readingMenuPanel", "lightPanel",
                                 "chapterGraph", "choices" };
    auto *startButton = host.window()->findChild<QPushButton *>(start);
    QVERIFY(startButton);
    QVERIFY(click(canvas, startButton));
    const int startIndex = tabs.indexOf(start);
    QVERIFY(startIndex >= 0);
    auto *startPanel = host.window()->findChild<QWidget *>(panels[startIndex]);
    QVERIFY(startPanel);
    QTRY_VERIFY(startPanel->isVisible());
    for (int index = 0; index < tabs.size(); ++index) {
        if (tabs[index] == "navigationLight")
            continue;
        auto *button = host.window()->findChild<QPushButton *>(tabs[index]);
        auto *destination = host.window()->findChild<QWidget *>(panels[index]);
        QVERIFY(button);
        QVERIFY(destination);
        QVERIFY2(button->isVisible() && button->isEnabled(), qPrintable(tabs[index]));
        QVERIFY(click(canvas, button));
        QVERIFY2(!host.session()->busy(), qPrintable(tabs[index]));
        if (tabs[index] == start) {
            QTRY_VERIFY(!startPanel->isVisible());
        } else {
            QTRY_VERIFY(destination->isVisible());
            if (tabs[index] != "navigationText" && tabs[index] != "navigationLayout")
                QVERIFY(!startPanel->isVisible());
        }
        QTRY_VERIFY(!host.session()->busy());
        QCOMPARE(panelState(), state);
        QCOMPARE(page->image.cacheKey(), image);
        QVERIFY(toolbar->isVisible());
        QVERIFY2(startButton->isVisible() && startButton->isEnabled(), qPrintable(start));
        QVERIFY(click(canvas, startButton));
        QVERIFY2(!host.session()->busy(), qPrintable(start));
        QTRY_VERIFY(startPanel->isVisible());
        QVERIFY(!host.session()->busy());
        if (start == "navigationStats") {
            QTRY_COMPARE(
                    host.window()->findChild<QLabel *>("graphChapterPosition")->text(),
                    strings::get("stats.page_of")
                            .arg(host.session()->chapterPage())
                            .arg(headerfooter::pageTotal(host.session()->chapterPages(),
                                                         host.session()->bookPagesEstimated())));
        }
        QCOMPARE(page->image.cacheKey(), image);
        QVERIFY(toolbar->isVisible());
    }
    if (start == "navigationText") {
        auto *font = host.window()->findChild<QPushButton *>("appearanceFont");
        auto *choices = host.window()->findChild<QWidget *>("choices");
        QVERIFY(font);
        QVERIFY(choices);
        QVERIFY(click(canvas, font));
        QTRY_VERIFY(choices->isVisible());
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("fontClose")));
        QTRY_VERIFY(startPanel->isVisible() && !choices->isVisible());
        QCOMPARE(page->image.cacheKey(), image);
        QVERIFY(toolbar->isVisible());
    }
}

// Navigate Mode opens the scrubber without a tap on the Navigate tab.
void ReaderLifecycleTests::progressDefaultNavigate_data()
{
    QTest::addColumn<QString>("timing");
    QTest::newRow("default") << QString("default");
    QTest::newRow("battery") << QString("battery_efficient");
}

void ReaderLifecycleTests::progressDefaultNavigate()
{
    QFETCH(QString, timing);
    renderingMode::setOverride(2);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.preferences(),
            { { "default_menu_view", "seek" }, { "hybrid_pagination", timing } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *session = host.session();
    QTRY_VERIFY(!session->busy());
    session->editAppearance(appearance::Patch({ { "font_pixels", session->fontSize() + 2 } }));
    QTRY_VERIFY(!session->busy());
    QVERIFY(session->paginationDeferred());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *seek =
            dynamic_cast<ui::PageScrubber *>(host.window()->findChild<QWidget *>("pageScrubber"));
    QVERIFY(seek);
    QTRY_VERIFY(seek->isVisible() && seek->selecting());
    QCOMPARE(session->paginationDeferred(), timing == "battery_efficient");
}

// Checks that Light replaces the default view, its tab restores that view, and outside taps return to reading.
void ReaderLifecycleTests::lightReplacesDefaultMenu_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("menuView");
    QTest::addColumn<QString>("action");
    for (bool dark : { false, true })
        for (const auto *view : { "none", "seek", "stats" })
            for (const auto *action : { "tab", "outside", "Text", "Layout", "Chapters", "Settings",
                                        "Seek", "Stats", "dismiss" }) {
                if ((QString(action) == "Seek" && QString(view) == "seek")
                    || (QString(action) == "Stats" && QString(view) == "stats"))
                    continue;
                QTest::newRow(
                        qPrintable(QString("%1-%2-%3").arg(view, dark ? "dark" : "light", action)))
                        << dark << QString::fromLatin1(view) << QString::fromLatin1(action);
            }
}

void ReaderLifecycleTests::lightReplacesDefaultMenu()
{
    QFETCH(bool, dark);
    QFETCH(QString, menuView);
    QFETCH(QString, action);

    class Light final : public LightControls
    {
    public:
        bool initialize() override { return true; }

        bool hasWarmth() const override { return false; }

        int warmth() const override { return 0; }

        int warmthMinimum() const override { return 0; }

        int warmthMaximum() const override { return 0; }

        int warmthStep() const override { return 1; }

        bool automaticWarmth() const override { return false; }

        int setWarmth(int) override { return -1; }

        bool saveWarmth() override { return false; }

        bool setAutomaticWarmth(bool) override { return false; }

        bool beginGesture() override { return false; }

        int setGestureLevel(int) override { return -1; }

        void finishGesture(bool) override { }

        int brightness() const override { return 50; }

        bool gesturing() const override { return false; }
    };

    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(),
                               { { "dark_mode", dark }, { "default_menu_view", menuView } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [](QWidget *) { return std::make_unique<Light>(); };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    if (opened.isEmpty())
        QVERIFY(opened.wait(30000));
    QCOMPARE(opened.count(), 1);
    QVERIFY(host.window());
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *toolbar = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *stats = host.window()->findChild<QWidget *>("chapterGraph");
    auto *seek =
            dynamic_cast<ui::PageScrubber *>(host.window()->findChild<QWidget *>("pageScrubber"));
    auto *light = host.window()->findChild<QWidget *>("lightPanel");
    auto *tab = host.window()->findChild<QPushButton *>("navigationLight");
    QVERIFY(page && toolbar && stats && seek && light && tab);
    const auto position = host.session()->state().value("position");
    const auto image = page->image.cacheKey();
    const QPoint paper(nativeSize.width() / 2, nativeSize.height() / 4);
    QVERIFY(clickAt(canvas, paper));
    QTRY_VERIFY(toolbar->isVisible());
    QCOMPARE(stats->isVisible(), menuView == "stats");
    if (menuView == "seek")
        QTRY_VERIFY(seek->previewReady());

    class DefaultShows final : public QObject
    {
    public:
        int count = 0;

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Show)
                ++count;
            return false;
        }
    } defaultShows;

    QVERIFY(click(canvas, tab));
    QTRY_VERIFY(light->isVisible());
    QVERIFY(!stats->isVisible());
    QVERIFY(!seek->isVisible());
    QVERIFY(tab->isChecked());
    QVERIFY(toolbar->isVisible());
    if (menuView == "stats")
        stats->installEventFilter(&defaultShows);
    else if (menuView == "seek") {
        // Both the chapter bar and the whole-book slider show this label.
        auto *range = seek->findChild<QWidget *>("scrubberRange");
        QVERIFY(range);
        range->installEventFilter(&defaultShows);
    }
    if (action == "tab")
        QVERIFY(click(canvas, tab));
    else if (action == "outside")
        QVERIFY(clickAt(canvas, paper));
    else if (action == "dismiss") {
        // Exercise full-menu dismissal directly through the page action,
        // independently of the outside-Light event filter.
        QVERIFY(page->tapped);
        page->tapped(paper);
    } else {
        const auto name = action == "Settings" ? QString("readingMenuSettings")
                                               : QString("navigation%1").arg(action);
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>(name)));
    }
    QTRY_VERIFY(!light->isVisible());
    QVERIFY(!tab->isChecked());
    const bool restoring = action == "tab";
    if (restoring) {
        QTRY_COMPARE(stats->isVisible(), menuView == "stats");
        QTRY_COMPARE(seek->isVisible() && seek->barBounds().height() > 0, menuView == "seek");
        if (menuView == "seek")
            QTRY_VERIFY(seek->previewReady());
        QCOMPARE(defaultShows.count, menuView == "none" ? 0 : 1);
        QVERIFY(toolbar->isVisible());
    } else {
        QCOMPARE(defaultShows.count, 0);
        QTRY_COMPARE(stats->isVisible(), action == "Stats");
        QTRY_COMPARE(seek->isVisible() && seek->barBounds().height() > 0, action == "Seek");
        if (action == "dismiss" || action == "outside") {
            QVERIFY(!toolbar->isVisible());
            QVERIFY(!host.window()->findChild<QWidget *>("bottomNavigation")->isVisible());
            QVERIFY(clickAt(canvas, paper));
            QTRY_VERIFY(toolbar->isVisible());
            QTRY_COMPARE(stats->isVisible(), menuView == "stats");
            QTRY_COMPARE(seek->isVisible() && seek->barBounds().height() > 0, menuView == "seek");
            QCOMPARE(defaultShows.count, menuView == "none" ? 0 : 1);
        } else {
            const auto panel = action == "Chapters" ? "choices"
                    : action == "Settings"          ? "settingsPanel"
                                                    : "readingMenuPanel";
            if (action == "Text" || action == "Layout" || action == "Chapters"
                || action == "Settings")
                QTRY_VERIFY(host.window()->findChild<QWidget *>(panel)->isVisible());
            QVERIFY(toolbar->isVisible());
        }
    }
    QCOMPARE(opened.count(), 1);
    QCOMPARE(host.session()->state().value("position"), position);
    QCOMPARE(page->image.cacheKey(), image);
    QCOMPARE(storage::readJson(paths.preferences()).value("default_menu_view").toString(),
             menuView);
}

// Jumping from Chapters or Search keeps the panel and tapped row highlighted
// until the destination page is ready, then switches directly to the new page.
void ReaderLifecycleTests::jumpKeepsPanelUntilPageReady()
{
    QTemporaryDir directory;
    QVERIFY(test::writeBook(directory.path(), "chapters.epub", test::engineBook(false, 4, 10)));
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("chapters.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    const auto initialImage = page->image.cacheKey();

    // Chapters jump: hold the worker so we can observe the waiting state.
    QVERIFY(clickAt(canvas, reader->rect().center()));
    QVERIFY(click(canvas, reader->findChild<QWidget *>("navigationChapters")));
    auto *choices = reader->findChild<QWidget *>("choices");
    QTRY_VERIFY(choices && choices->isVisible());
    auto *chapter2 = reader->findChild<QPushButton *>("chapter2");
    auto *chapter1 = reader->findChild<QPushButton *>("chapter1");
    QVERIFY(chapter2 && chapter1);

    int pagePaintsWhileWaiting = 0;

    struct PaintCounter : QObject
    {
        int *count;

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Paint)
                ++*count;
            return false;
        }
    } counter;

    counter.count = &pagePaintsWhileWaiting;

    auto gate = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
    auto release = qScopeGuard([gate] { gate->release(); });

    page->installEventFilter(&counter);
    QVERIFY(click(canvas, chapter2));
    QCoreApplication::processEvents();
    QVERIFY(host.session()->busy());
    QVERIFY(choices->isVisible());
    QVERIFY(chapter2->isDown());
    QCOMPARE(page->image.cacheKey(), initialImage);
    QCOMPARE(pagePaintsWhileWaiting, 0);

    // A second tap while waiting must be ignored.
    QVERIFY(click(canvas, chapter1));
    QCoreApplication::processEvents();
    QVERIFY(choices->isVisible());
    QVERIFY(chapter2->isDown());

    page->removeEventFilter(&counter);
    release.dismiss();
    gate->release();
    QTRY_VERIFY(!host.session()->busy());
    QTRY_VERIFY(!choices->isVisible());
    QVERIFY(!reader->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    QVERIFY(!chapter2->isDown());
    QVERIFY(page->image.cacheKey() != initialImage);

    // Search jump: panel stays visible with the tapped row down until ready.
    const auto beforeSearch = page->image.cacheKey();
    QVERIFY(clickAt(canvas, reader->rect().center()));
    auto *searchOpen = reader->findChild<QPushButton *>("readingMenuSearchOpen");
    QTRY_VERIFY(searchOpen && searchOpen->isVisible());
    QVERIFY(click(canvas, searchOpen));
    auto *query = reader->findChild<QLineEdit *>("searchQuery");
    QTRY_VERIFY(query && query->isVisible());
    auto *searchPanel = query->parentWidget();
    QVERIFY(searchPanel && searchPanel->isVisible());
    query->setText("chapter");
    emit query->returnPressed();
    QPushButton *result0 = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((result0 = reader->findChild<QPushButton *>("searchResult0"))
                                     && result0->isVisible() && result0->isEnabled(),
                             10000);

    auto searchGate = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [searchGate] { searchGate->acquire(); }, Qt::QueuedConnection);
    auto releaseSearch = qScopeGuard([searchGate] { searchGate->release(); });

    pagePaintsWhileWaiting = 0;
    page->installEventFilter(&counter);
    QVERIFY(click(canvas, result0));
    QCoreApplication::processEvents();
    QVERIFY(host.session()->busy());
    QVERIFY(query->isVisible());
    QVERIFY(result0->isDown());
    QCOMPARE(page->image.cacheKey(), beforeSearch);
    QCOMPARE(pagePaintsWhileWaiting, 0);

    // Releasing a second tap on the same row must not clear its highlight.
    QVERIFY(click(canvas, result0));
    QVERIFY(result0->isDown());
    QVERIFY(query->isVisible());
    QCOMPARE(page->image.cacheKey(), beforeSearch);

    page->removeEventFilter(&counter);
    releaseSearch.dismiss();
    searchGate->release();
    QTRY_VERIFY(!host.session()->busy());
    QTRY_VERIFY(!query->isVisible());
    QVERIFY(!reader->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    QVERIFY(!result0->isDown());
    QVERIFY(page->image.cacheKey() != beforeSearch);
}
