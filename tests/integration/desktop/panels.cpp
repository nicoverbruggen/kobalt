#include "ui/controls/buttons/button.h"
#include "ui/controls/indicators/wifi_indicator.h"
#include "ui/controls/indicators/bluetooth_indicator.h"
#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"
#include "composition.h"
#include "app/reader_window.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/light/light_panel.h"
#include "app/reader/light/light_swipe_notice.h"
#include "app/reader/navigation/bottom_navigation.h"
#include "app/reader/navigation/zen_stats_panel.h"
#include "hosts/kobo/common/native_font_scale.h"
#include "support/hostile_host.h"

using namespace desktop_tests;

// Check the actual sibling order before opening a panel can raise it.
static void checkPanelStack(QWidget *reader)
{
    const auto &children = reader->children();
    const auto index = [&](const char *name) {
        return children.indexOf(reader->findChild<QWidget *>(name, Qt::FindDirectChildrenOnly));
    };
    int previous = -1;
    for (const char *name :
         { "dictionary", "linkPanel", "search", "imageViewer", "readingMenuControlsTop" }) {
        const auto current = index(name);
        QVERIFY2(current > previous, name);
        previous = current;
    }
    QVERIFY(index("chapterGraph") >= 0);
    QVERIFY(index("chapterGraph") < index("bottomNavigation"));
    QVERIFY(index("bottomNavigation") < index("choices"));
    QVERIFY(index("choices") < index("pinnedBookmarks"));
    auto *busy = reader->findChild<QWidget *>("updatingText");
    QVERIFY(busy);
    while (busy->parentWidget() != reader)
        busy = busy->parentWidget();
    const auto feedback = index("wordNotice");
    QCOMPARE(feedback >= 0, annotationDatabaseEnabled());
    QVERIFY(index("bookmarkList") >= 0);
    QVERIFY(index("bookmarkList") < (feedback >= 0 ? feedback : children.indexOf(busy)));
    QVERIFY(children.indexOf(busy) < index("annotationPopover"));
}

// The Library prepares the real reader widgets. A direct switch reuses
// the controls after clearing the previous book's actions and labels.
void DesktopTests::preparedReaderPanels()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QWidget *holder = nullptr;
    for (auto *window : QApplication::topLevelWidgets())
        if (window->objectName() == QLatin1String("preparedReaderControls"))
            holder = window;
    QVERIFY(holder && !holder->isVisible());
    // The settings are the last part, and the navigation comes with them.
    QTRY_VERIFY(holder->findChild<QWidget *>("bottomNavigation"));
    const QPointer<QWidget> search = holder->findChild<QWidget *>("search");
    const QPointer<QWidget> toolbar = holder->findChild<QWidget *>("readingMenuControlsTop");
    const QPointer<QWidget> choices = holder->findChild<QWidget *>("choices");
    const QPointer<QWidget> bar = holder->findChild<QWidget *>("bottomNavigation");
    const QPointer<QWidget> pin = holder->findChild<QWidget *>("pinnedBookmark0");
    const QPointer<QPushButton> recent = holder->findChild<QPushButton *>("readingMenuRecentBooks");
    const QPointer<QPushButton> link = holder->findChild<QPushButton *>("navigationLinkReturn");
    const QPointer<QWidget> stats = holder->findChild<QWidget *>("zenStatsPanel");
    QVERIFY(search && toolbar && choices && bar && pin && recent && link && stats);
    const auto checkActions = [&] {
        for (const char *name :
             { "readingMenuSettings", "readingMenuBookmarks", "readingMenuAnnotate",
               "readingMenuSearchOpen", "readingMenuKosyncManual", "formattingWarning",
               "memoryLimitWarning" }) {
            auto *action = dynamic_cast<ui::Button *>(toolbar->findChild<QPushButton *>(name));
            QVERIFY2(action, name);
            QCOMPARE(action->paintMode(), ui::ButtonPaintMode::ToolbarCell);
            QCOMPARE(action->size(),
                     QSize(ui::metrics::chrome::cellWidth, ui::metrics::chrome::actionHeight));
            QVERIFY2(!action->accessibleName().isEmpty(), name);
        }
    };
    checkActions();
    QVERIFY(holder->findChild<QWidget *>("appearanceFont"));
    QVERIFY(holder->findChild<QWidget *>("settingsZenSettings"));

    const QString second = fixture.paths.directory + "/second.epub";
    QVERIFY(QFile::copy(book, second));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    QPointer<QWidget> previousReader;
    for (const auto &path : { book, second, book }) {
        const int before = opened.count();
        QPointer<QWidget> painted;
        PaintCounter firstPage([&](QObject *object, const QRegion &) {
            if (painted || object->objectName() != QLatin1String("readingPage"))
                return;
            painted = qobject_cast<QWidget *>(object->parent());
            QVERIFY(painted);
            checkPanelStack(painted);
            for (const char *name :
                 { "imageViewer", "chapterGraph", "choices", "search", "bookmarkList" }) {
                const auto *panel = painted->findChild<QWidget *>(name, Qt::FindDirectChildrenOnly);
                QVERIFY2(panel && panel->isHidden(), name);
                QCOMPARE(panel->width(), painted->width());
                QVERIFY2(panel->height() > 0, name);
            }
        });
        qApp->installEventFilter(&firstPage);
        fixture.window.openBook(path);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), before + 1, 10000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_COMPARE(painted.data(), fixture.window.readerWindow());
        qApp->removeEventFilter(&firstPage);
        QVERIFY(!previousReader);
        previousReader = painted;
        QCOMPARE(painted->findChild<QWidget *>("bottomNavigation"), bar.data());
        QCOMPARE(painted->findChild<QWidget *>("pinnedBookmark0"), pin.data());
        QCOMPARE(painted->findChild<QWidget *>("zenStatsPanel"), stats.data());
        QCOMPARE(painted->findChild<QPushButton *>("readingMenuRecentBooks"), recent.data());
        QVERIFY(link && link->text().isEmpty() && link->accessibleName().isEmpty());
        QVERIFY(pin && !pin->property("bookmark_position").isValid() && pin->toolTip().isEmpty());
        QVERIFY(recent && !recent->isChecked());
        auto *zen = static_cast<reader::ZenStatsPanel *>(stats.data());
        QVERIFY(zen && zen->text().isEmpty());
        QCOMPARE(fixture.widget("readingMenuControlsTop"), toolbar.data());
        QCOMPARE(fixture.window.readerWindow()->findChild<QWidget *>("search"), search.data());
        auto *attachedChoices = fixture.window.readerWindow()->findChild<QWidget *>("choices");
        QVERIFY(attachedChoices);
        if (before == 0)
            QCOMPARE(attachedChoices, choices.data());
        QVERIFY(fixture.press("readingPage"));
        checkActions();
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QCOMPARE(fixture.widget("search"), search.data());
        auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
        QVERIFY(query && query->text().isEmpty());
        query->setText("Trevelyan");
        QVERIFY(fixture.press("searchSubmit"));
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.visible("search"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (before < 2) {
            static_cast<reader::BottomNavigation *>(bar.data())
                    ->setReturnLabel("Return to first", "Old chapter");
            zen->setFigures({ { { { "123", "min" } }, "Old book" } });
            pin->setProperty("bookmark_position", "old chapter");
            pin->setToolTip("Old book");
            recent->setChecked(true);
            QVERIFY(!link->text().isEmpty() && !zen->text().isEmpty() && recent->isChecked());
        }
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(fixture.visible("choices") && fixture.visible("chapter1"));
}

void DesktopTests::preparedLightScale_data()
{
    QTest::addColumn<double>("nativeScale");
    QTest::addColumn<int>("textSize");
    QTest::newRow("default") << 1.0 << 0;
    QTest::newRow("large-interface") << 1.0 << 125;
    QTest::newRow("large-print") << 2.0 << 0;
}

// Kobo Large Print must not enlarge the prepared light rows or swipe notice a second time.
void DesktopTests::preparedLightScale()
{
    QFETCH(double, nativeScale);
    QFETCH(int, textSize);
    const auto sheet = qApp->styleSheet();
    const auto scale = qApp->property("fontScale");
    const auto platform = ui::platformTextScale();
    const auto size = ui::interfaceTextSize();
    const auto restore = qScopeGuard([&] {
        qApp->setStyleSheet(sheet);
        qApp->setProperty("fontScale", scale);
        ui::setLargeText(platform);
        ui::setInterfaceTextSize(size);
    });
    test::HostileFontScale zoom;
    qApp->installEventFilter(&zoom);
    // Force a font change at polish so the desktop scale simulator sees it
    // even when a label already has the interface font.
    qApp->setStyleSheet(test::hostileHostSheet() + " QLabel { font-family: serif; }");
    if (nativeScale > 1)
        qApp->setProperty("fontScale", nativeScale);
    ui::setLargeText(nickel::nativeFontScale());
    ui::setInterfaceTextSize(textSize);

    auto state = std::make_shared<GestureLightState>();
    state->brightness = state->initialBrightness = 70;
    state->warmth = 60;
    GestureLight light(state);
    QWidget page;
    page.resize(1072, 1448);
    auto services = desktop::readerHostServices();
    services.hardware.light = [state](QWidget *) { return std::make_unique<GestureLight>(state); };
    std::shared_ptr<reader::PreparedControls> controls;
    QJsonObject preferences;
    // Nickel restores Large Print between preparation turns, before Qt delivers
    // pending polish requests to the hidden reader.
    const auto prepare = [&](bool onePart) {
        nickel::NativeFontScaleScope building;
        return reader::prepareControls(controls, services.display, services.hardware,
                                       services.integrations, false, &preferences, &page, onePart);
    };
    QVERIFY(!prepare(true));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::PolishRequest);
    QVERIFY(prepare(false));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::PolishRequest);

    auto *reader = page.findChild<QWidget *>("preparedReaderControls");
    QVERIFY(reader);
    nickel::ignoreNativeFontScale(reader);
    reader->resize(page.size());
    page.show();
    reader->show();
    auto *panel = dynamic_cast<LightPanel *>(reader->findChild<QWidget *>("lightPanel"));
    auto *notice =
            dynamic_cast<ui::LightSwipeNotice *>(reader->findChild<QWidget *>("brightnessNotice"));
    QVERIFY(panel && notice);
    panel->bind(light);
    panel->setEdgeGesturesEnabled(true, true);
    QVERIFY(panel->open());
    for (const auto &name : { QStringLiteral("brightness"), QStringLiteral("warmth") }) {
        auto *title = panel->findChild<QLabel *>(name + "Caption");
        auto *prefix = panel->findChild<QLabel *>(name + "CurrentPrefix");
        auto *value = panel->findChild<QLabel *>(name + "Value");
        QVERIFY(title && prefix && value);
        QVERIFY(!value->text().isEmpty());
        QCOMPARE(title->font().pixelSize(), int(ui::metrics::text::secondary));
        for (auto *label : { title, prefix, value })
            QVERIFY2(ui::measurePrivateText(label->text(), label->font()) <= label->width(),
                     qPrintable(label->objectName()));
    }
    panel->hide();
    notice->centerIn(reader->size());
    notice->show();
    for (bool warmth : { false, true }) {
        notice->setLevel(warmth, 70);
        for (const auto *name : { "lightSwipeValue", "lightSwipeCaption" }) {
            auto *label = notice->findChild<QLabel *>(name);
            QVERIFY(label);
            QCOMPARE(label->font().pixelSize(), label->height());
            QVERIFY2(ui::measurePrivateText(label->text(), label->font()) <= label->width(), name);
        }
    }
}

void DesktopTests::preparedPanelsOpen_data()
{
    QTest::addColumn<QString>("panel");
    for (const char *panel : { "chapters", "bookmarks", "search", "stats", "dictionary" })
        QTest::newRow(panel) << QString::fromLatin1(panel);
}

void DesktopTests::preparedPanelsOpen()
{
    QFETCH(QString, panel);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    if (panel == "chapters") {
        QVERIFY(fixture.widget("choices") && !fixture.visible("choices"));
        QVERIFY(fixture.press("navigationChapters"));
        QTRY_VERIFY(fixture.visible("choices") && fixture.visible("chapter1"));
        QVERIFY(fixture.press("chapter1"));
        QTRY_VERIFY(!fixture.visible("choices"));
    } else if (panel == "bookmarks") {
        QVERIFY(fixture.widget("bookmarkList") && !fixture.visible("bookmarkList"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        QTRY_VERIFY(fixture.visible("bookmarkList"));
        QVERIFY(fixture.press("bookmarkListClose"));
        QTRY_VERIFY(!fixture.visible("bookmarkList"));
        // Closing Bookmarks restores the bar directly below Contents.
        QVERIFY(fixture.widget("choices") && !fixture.visible("choices"));
        auto *reader = fixture.window.readerWindow();
        const auto children = reader->children();
        const auto order = [&](const char *name) {
            return children.indexOf(reader->findChild<QWidget *>(name, Qt::FindDirectChildrenOnly));
        };
        QVERIFY(order("bottomNavigation") >= 0);
        QCOMPARE(order("bottomNavigation") + 1, order("choices"));
    } else if (panel == "search") {
        QVERIFY(fixture.widget("search") && !fixture.visible("search"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QTRY_VERIFY(fixture.visible("search") && fixture.visible("searchQuery"));
        qobject_cast<QLineEdit *>(fixture.widget("searchQuery"))->setText("Trevelyan");
        QVERIFY(fixture.press("searchSubmit"));
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.visible("search"));
    } else if (panel == "stats") {
        QVERIFY(fixture.widget("chapterGraph") && !fixture.visible("chapterGraph"));
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        // Placed above the bottom bar, as Stats built with the window is.
        auto *graph = fixture.widget("chapterGraph");
        QVERIFY(graph->height() > 0
                && graph->geometry().bottom() < fixture.widget("bottomNavigation")->y());
    } else {
        openPrologueBody(fixture);
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        const auto point = fixture.wordPoint();
        QVERIFY(fixture.widget("dictionary") && !fixture.visible("dictionary"));
        QVERIFY(fixture.selectWord(page, point));
        QTRY_VERIFY(fixture.visible("dictionary"));
        QVERIFY(!qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text().isEmpty());
        QVERIFY(fixture.dismissDictionary());
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
}

// A new interface text size prepares fresh panels at the new
// size. They open as before.
void DesktopTests::preparedPanelsAfterTextSize()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<QWidget> oldChoices = fixture.widget("choices"),
                      oldBookmarks = fixture.widget("bookmarkList"),
                      oldDictionary = fixture.widget("dictionary");
    QPointer<QWidget> oldNotice = fixture.widget("wordNotice");
    QVERIFY(oldChoices && oldBookmarks && oldDictionary);
    QCOMPARE(!oldNotice.isNull(), annotationDatabaseEnabled());
    const auto request = static_cast<kobalt::DictionaryPanel *>(oldDictionary.data())->requested;
    QVERIFY(request);
    QVERIFY(openTextSizeOption(fixture));
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_COMPARE(ui::textScale(), 1.15);
    QVERIFY(!oldChoices && !oldBookmarks && !oldDictionary && !oldNotice);
    checkPanelStack(fixture.window.readerWindow());
    request(QStringLiteral("obsolete"));
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(!fixture.visible("wordNotice"));
    QTRY_VERIFY(fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.visible("choices") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmarkList"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(!fixture.visible("bookmarkList"));
}

// The rebuilt controls show the state that only the old ones held: the
// radios, annotation mode, pinned bookmarks and the Navigate bookmark
// marks. Back to results goes, as the search results went with the old
// search panel.
void DesktopTests::liveTextSizeReplayedState()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    std::function<bool(bool)> setBluetooth;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.diagnostics.simulateRadios(SimulatedRadios::Kobo4);
        setBluetooth = services.hardware.setBluetooth;
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    const auto wifi = [&] { return dynamic_cast<ui::WifiIndicator *>(fixture.widget("menuWifi")); };
    const auto bluetooth = [&] {
        return dynamic_cast<ui::BluetoothIndicator *>(fixture.widget("menuBluetooth"));
    };
    QVERIFY(setBluetooth && setBluetooth(true));
    QTRY_VERIFY(wifi() && wifi()->active() && bluetooth() && bluetooth()->active());
    const auto openMenu = [&] {
        if (!fixture.visible("readingMenuSettings") && !fixture.press("readingPage"))
            return false;
        return QTest::qWaitFor([&] { return fixture.visible("readingMenuSettings"); });
    };
    // A pinned bookmark on this page.
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    QVERIFY(openMenu());
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinEditor"));
    auto *pinName = qobject_cast<QLineEdit *>(fixture.widget("pinName"));
    QVERIFY(pinName);
    pinName->setText("Map");
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(fixture.visible("pinnedBookmark0"));
    const auto bookmarkPages = fixture.state().value("bookmark_pages").toArray();
    QCOMPARE(bookmarkPages.size(), 1);
    // A search jump offers Back to results.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    auto *query = reader->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query);
    composeText(query, "Trevelyan");
    QVERIFY(fixture.press("searchSubmit"));
    QCOMPARE(query->text(), QString("Trevelyan"));
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY(!fixture.visible("search") && !fixture.state().value("busy").toBool());
    QVERIFY(openMenu());
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
             strings::get("search_panel.back_to_results"));
    // Annotation mode, then Settings.
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(openMenu());
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(openTextSizeOption(fixture));
    QPointer<QWidget> oldWifi = wifi(), oldBluetooth = bluetooth(),
                      oldPin = fixture.widget("pinnedBookmark0"),
                      oldAnnotate = fixture.widget("readingMenuAnnotate"),
                      oldScrubber = fixture.widget("pageScrubber");
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_COMPARE(ui::textScale(), 1.15);
    QVERIFY(!oldWifi && !oldBluetooth && !oldPin && !oldAnnotate && !oldScrubber);
    QTRY_VERIFY(fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(wifi() && wifi()->active());
    QVERIFY(bluetooth() && bluetooth()->active());
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QCOMPARE(scrubber->markedPages(), QVector<int>{ bookmarkPages.first().toInt() });
    QVERIFY(openMenu());
    auto *annotate = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(annotate && annotate->isEnabled() && annotate->isChecked());
    // The pins show outside annotation mode.
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QTRY_VERIFY(!annotate->isChecked());
    QVERIFY(openMenu());
    QTRY_VERIFY(fixture.visible("pinnedBookmark0"));
    QVERIFY(!fixture.visible("scrubberReturn"));
    QVERIFY(!fixture.visible("navigationLinkReturn"));
    QVERIFY(!fixture.visible("scrubberStay"));
    QVERIFY(!fixture.visible("navigationLinkStay"));
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QCOMPARE(opened.count(), 1);
}
