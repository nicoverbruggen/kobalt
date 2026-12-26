#include "suite.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::searchScopeAfterNavigation_data()
{
    QTest::addColumn<int>("start");
    QTest::newRow("fresh") << 0;
    QTest::newRow("closed") << 1;
    QTest::newRow("followed") << 2;
    QTest::newRow("edited-after-return") << 3;
}

void DesktopTests::searchScopeAfterNavigation()
{
    QFETCH(int, start);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openSearch = [&] {
        if (!fixture.visible("readingMenuSearchOpen"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QTRY_VERIFY(fixture.visible("searchQuery"));
    };
    if (start) {
        openSearch();
        auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
        QVERIFY(query);
        query->setText("the");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY(fixture.visible("searchResult0") && fixture.searchResultsReady());
        QVERIFY(fixture.press(start == 1 ? "searchBack" : "searchResult0"));
        QTRY_VERIFY(!fixture.visible("search") && !fixture.state().value("busy").toBool());
    }
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter3"));
    QVERIFY(fixture.press("chapter3"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(
            fixture.state().value("chapter_title").toString().contains("A Question of Direction"));
    const auto position = fixture.state().value("position");
    openSearch();
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(query && status);
    auto *location = fixture.widget("searchOriginalLocation");
    QVERIFY(location);
    QVERIFY(query->text().isEmpty());
    QVERIFY(!fixture.visible("searchResult0") && !fixture.visible("searchOriginal"));
    QCOMPARE(fixture.visible("searchPreviousResults"), start != 0);
    if (start == 3) {
        auto *panel = fixture.widget("search");
        auto *keyboard = panel->findChild<QWidget *>("widgetKeyboard");
        auto *previous = fixture.widget("searchPreviousResults");
        auto *title = fixture.widget("searchEmpty");
        QVERIFY(keyboard && keyboard->isVisible() && title && previous);
        const int top = fixture.widget("searchScopeStatus")->geometry().bottom() + 1;
        const int bottom = keyboard->y();
        QVERIFY(qAbs(previous->geometry().center().x() - panel->rect().center().x()) <= 1);
        QVERIFY(qAbs((title->y() - top) - (bottom - previous->geometry().bottom() - 1)) <= 1);
        QVERIFY(previous->geometry().bottom() < bottom);
        QVERIFY(fixture.press("searchPreviousResults"));
        QCOMPARE(query->text(), QString("the"));
        QTRY_VERIFY(fixture.visible("searchResult0"));
        QCOMPARE(location->property("text").toString(),
                 strings::get("search_panel.page_number").arg("I"));
    }
    query->setText("trevelyan");
    QVERIFY(fixture.press("searchScope"));
    QVERIFY(fixture.press("searchScope1"));
    QTRY_VERIFY(status->text() != strings::get("search_panel.searching"));
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(fixture.widget("searchScopeStatus")->property("text").toString(),
             QStringLiteral("10 matches up to this page"));
    QVERIFY(fixture.visible("searchResult0"));
    QTRY_VERIFY(fixture.searchResultsReady());
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("position") != position);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    if (start == 0) {
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph") && fixture.visible("navigationLinkReturn"));
        // The active tab must not thicken the rule above the stacked return row.
        auto *bar = fixture.widget("bottomNavigation");
        auto *stats = fixture.widget("navigationStats");
        const int x = stats->mapTo(bar, stats->rect().center()).x();
        const auto image = bar->grab().toImage();
        const auto scale = image.devicePixelRatio();
        const int y = qRound(int(ui::metrics::control::border) * scale);
        QCOMPARE(image.pixelColor(qRound(x * scale), y), image.pixelColor(image.width() / 2, y));
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("scrubberReturn"));
    }
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.visible("searchOriginal"));
    QVERIFY(fixture.press("searchOriginal"));
    QTRY_COMPARE(fixture.state().value("position"), position);
    if (start == 3) {
        // The previous list still belongs to Chapter Two after leaving it again.
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(1));
        QVERIFY(fixture.state().value("position") != position);
        openSearch();
        QVERIFY(fixture.press("searchPreviousResults"));
        QTRY_VERIFY(fixture.visible("searchOriginal"));
        QVERIFY(fixture.press("searchOriginal"));
        QTRY_COMPARE(fixture.state().value("position"), position);
    }
}

// Checks that reopened search results show the page numbers of a new layout.
void DesktopTests::searchPagesFollowLayout()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = fixture.window.readerWindow();
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QTRY_VERIFY(reader->readyForPresentation());
    const auto openSearch = [&] {
        if (!fixture.visible("readingMenuSearchOpen"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QTRY_VERIFY(fixture.visible("searchQuery"));
    };
    openSearch();
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(query && status);
    const auto search = [&] {
        query->setText("direction");
        QVERIFY(fixture.press("searchSubmit"));
        QTRY_VERIFY(status->text() != strings::get("search_panel.searching"));
        QTRY_VERIFY(fixture.visible("searchResult1") && fixture.searchResultsReady());
    };
    const auto shown = [&] { return fixture.widget("searchResult1")->accessibleName(); };
    search();
    const auto before = shown();
    QVERIFY(fixture.press("searchBack"));
    QTRY_VERIFY(!fixture.visible("search"));
    openSearch();
    QVERIFY(fixture.press("searchPreviousResults"));
    QTRY_VERIFY(fixture.visible("searchResult1") && fixture.searchResultsReady());
    QCOMPARE(shown(), before);
    fixture.window.resize(700, 600);
    QTRY_VERIFY(reader->readyForPresentation());
    QTRY_VERIFY(fixture.searchResultsReady());
    QTRY_VERIFY(shown() != before);
    const auto updated = shown();
    // A new search gives the same numbers.
    query->setText({});
    search();
    QCOMPARE(shown(), updated);
}

// Checks held links: the selection menu, the footnote panel and its refresh, a passage jump and return, and the website prompt.
void DesktopTests::links_data()
{
    bookmarks_data();
}

void DesktopTests::links()
{
    QFETCH(bool, dark);
    QVector<QUrl> urls;
    QVector<BrowserMode> modes;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.integrations.browserAvailable = [] { return true; };
        services.integrations.openBrowser = [&](const QUrl &url, QWidget *, BrowserMode mode) {
            urls.append(url);
            modes.append(mode);
            return urls.size() == 2;
        };
    });
    QVERIFY(fixture.prepared);
    auto content = test::linkBook();
    content["OEBPS/first.xhtml"].replace("https://example.org/book",
                                         "https://example.org/a%20book?name=A%26B&amp;part=2#note");
    QVERIFY(writeBook(fixture.directory.path(), "links.epub", content));
    const auto path = fixture.directory.path() + "/links.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = fixture.widget("readingPage");
    const auto origin = fixture.state().value("position");
    const auto note = fixture.linkPoint(path, "short note");
    QVERIFY(note.x() >= 0);
    QVERIFY(fixture.selectWord(page, note));
    QTRY_VERIFY(fixture.visible("selectionLink"));
    QVERIFY(!fixture.visible("dictionary"));
    auto *lookup = fixture.widget("selectionLookup"), *follow = fixture.widget("selectionLink"),
         *clear = fixture.widget("annotationCancel");
    QCOMPARE(lookup->geometry().top(), follow->geometry().top());
    QVERIFY(!fixture.visible("selectionAnnotate"));
    QVERIFY(lookup->geometry().left() < follow->geometry().left());
    QCOMPARE(lookup->geometry().top(), clear->geometry().top());
    QVERIFY(follow->geometry().left() < clear->geometry().left());
    QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    auto *reading = static_cast<ReadingPage *>(page);
    QVERIFY(reading->annotationHandleRect(true).isEmpty()
            && reading->annotationHandleRect(false).isEmpty());
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.selectWord(page, note));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    QVERIFY(headword);
    QVERIFY(headword->text() == "short" || headword->text() == "note");
    QTRY_VERIFY(!reading->annotationHandleRect(true).isEmpty()
                && !reading->annotationHandleRect(false).isEmpty());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!reading->annotationContains(note - QPoint(0, reading->topHeight())));
    QVERIFY(!fixture.visible("annotationPopover"));
    // Annotation tools require enabling the mode in the reading menu.
    QVERIFY(fixture.startAnnotation(page, note));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(!fixture.visible("selectionLink"));
    QVERIFY(fixture.press("annotationCancel"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.selectWord(page, note));
    QTRY_VERIFY(fixture.visible("selectionLink"));
    QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
    auto *reader = fixture.window.readerWindow();
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(reader && canvas);
    const QRegion damage(page->rect());
    android::takeRefreshFrame(reader, canvas->viewport(), damage);
    QVERIFY(fixture.press("selectionLink"));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QVERIFY(!fixture.widget("linkActions"));
    QVERIFY(!android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
    QVERIFY(!android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
    const auto originImage = reading->image;
    for (const auto *label : { "short note", "long note", "legacy note" }) {
        const auto reference = fixture.linkPoint(path, label);
        QVERIFY(reference.x() >= 0);
        QVERIFY(fixture.hold(page, reference));
        QTRY_VERIFY(fixture.visible("linkPanel"));
        QVERIFY(fixture.press("linkOpen"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool()
                    && fixture.state().value("position") != origin);
        QVERIFY(!fixture.visible("linkPanel"));
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("scrubberReturn"));
        QVERIFY(fixture.press("scrubberReturn"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCOMPARE(fixture.state().value("position"), origin);
        QCOMPARE(reading->image, originImage);
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
    }
    const auto passage = fixture.linkPoint(path, "later passage");
    QVERIFY(passage.x() >= 0);
    QVERIFY(fixture.hold(page, passage));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("position") != origin);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), origin);
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    // The same passage now opens in a card on both tap and Follow link.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsFootnoteDetection"));
    auto *detection =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsFootnoteDetection"));
    QVERIFY(detection);
    auto *rows = detection->parentWidget()->layout();
    QCOMPARE(rows->indexOf(detection), rows->indexOf(fixture.widget("settingsTappableLinks")) + 1);
    QCOMPARE(detection->caption(), strings::get("settings.footnote_detection_standard").toUpper());
    QVERIFY(fixture.press("settingsFootnoteDetection"));
    QTRY_VERIFY(fixture.visible("settingsFootnoteDetection_more"));
    const auto *standard = dynamic_cast<ui::DescribedOption *>(
            fixture.widget("settingsFootnoteDetection_standard"));
    const auto *more =
            dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsFootnoteDetection_more"));
    QVERIFY(standard && more && standard->isChecked() && !more->isChecked());
    for (const auto *option : { standard, more }) {
        QVERIFY(option->presentation().indicator == ui::DescribedOption::Indicator::Radio);
        QVERIFY(!option->descriptionText().isEmpty());
    }
    QVERIFY(fixture.press("settingsFootnoteDetection_more"));
    QTRY_VERIFY(!fixture.visible("settingsFootnoteDetectionPopup"));
    QCOMPARE(detection->caption(), strings::get("settings.footnote_detection_more").toUpper());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences())
                        .value(appearance::moreFootnotesKey)
                        .toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.click(page, passage));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    QVERIFY(fixture.hold(page, passage));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("linkOpen"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("position") != origin);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_COMPARE(fixture.state().value("position"), origin);
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsFootnoteDetection"));
    QVERIFY(fixture.press("settingsFootnoteDetection"));
    QTRY_VERIFY(fixture.visible("settingsFootnoteDetection_more"));
    QVERIFY(qobject_cast<QCheckBox *>(fixture.widget("settingsFootnoteDetection_more"))
                    ->isChecked());
    QVERIFY(fixture.press("settingsFootnoteDetection_standard"));
    QTRY_VERIFY(!fixture.visible("settingsFootnoteDetectionPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences())
                         .value(appearance::moreFootnotesKey)
                         .toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    const auto missing = fixture.linkPoint(path, "missing passage");
    QVERIFY(missing.x() >= 0);
    QVERIFY(fixture.hold(page, missing));
    QTRY_VERIFY(fixture.visible("sectionConfirmation"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("sectionCancel"));
    QTRY_VERIFY(!fixture.visible("sectionConfirmation"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.hold(page, missing));
    QTRY_VERIFY(fixture.visible("sectionConfirmation"));
    QVERIFY(fixture.press("sectionGo"));
    QTRY_VERIFY(!fixture.visible("sectionConfirmation") && !fixture.state().value("busy").toBool()
                && fixture.state().value("position") != origin);
    QVERIFY(fixture.linkPoint(path, "Return through a link").x() >= 0);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), origin);
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    const auto website = fixture.linkPoint(path, "website");
    QVERIFY(website.x() >= 0);
    QVERIFY(fixture.hold(page, website));
    QTRY_VERIFY(fixture.visible("browserConfirmation"));
    QVERIFY(!fixture.widget("linkActions"));
    QCOMPARE(fixture.state().value("position"), origin);
    // Cancel never calls the host. A failed launch leaves the confirmation available for retry.
    QVERIFY(fixture.press("linkNo"));
    QTRY_VERIFY(!fixture.visible("browserConfirmation"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(urls.isEmpty());
    QVERIFY(fixture.hold(page, website));
    QTRY_VERIFY(fixture.visible("browserConfirmation"));
    // The hidden footnote panel also has a linkOpen button.
    auto *confirm = fixture.widget("browserConfirmation")->findChild<QPushButton *>("linkOpen");
    QVERIFY(confirm && fixture.click(confirm));
    QTRY_VERIFY(fixture.visible("browserError"));
    QCOMPARE(urls.size(), 1);
    QCOMPARE(urls.first().toEncoded(),
             QByteArray("https://example.org/a%20book?name=A%26B&part=2#note"));
    QVERIFY(fixture.click(confirm));
    QTRY_VERIFY(!fixture.visible("browserConfirmation"));
    QCOMPARE(urls.size(), 2);
    QCOMPARE(urls.last(), urls.first());
    QCOMPARE(modes, (QVector<BrowserMode>{ BrowserMode::Modal, BrowserMode::Modal }));
    QCOMPARE(fixture.state().value("position"), origin);
}

// Checks the circular footnote highlights, with one shared edge and no double tint where neighbors overlap.
void DesktopTests::footnoteHighlightShapes()
{
    ReadingPage page(nullptr, [] { });
    page.resize(300, 400);
    auto palette = page.palette();
    palette.setColor(QPalette::Window, Qt::white);
    palette.setColor(QPalette::WindowText, Qt::black);
    page.setPalette(palette);
    const QVector<QRect> notes{ QRect(100, 100, 8, 32), QRect(120, 100, 8, 32) };
    page.revealLinks(notes, notes);
    const auto image = page.snapshot();
    const int top = page.topHeight();
    const auto gray = [&](int x, int y) { return qGray(image.pixel(x, y + top)); };
    QVERIFY(gray(94, 94) > 240); // Old rectangle corner is outside the circle.
    QVERIFY(gray(90, 116) < 255); // Lateral extension is highlighted.
    QVERIFY(gray(110, 116) > 0 && gray(110, 116) < 255);
    QCOMPARE(gray(110, 116), gray(118, 116)); // No double tint in the overlap.
    QCOMPARE(gray(102, 116), gray(110, 116)); // No leftover arc from the neighboring circle.
    QVERIFY(qMin(gray(114, 116), gray(115, 116)) < gray(110, 116)); // Shared clipped edge.
    for (int y = 90; y < 145; ++y)
        for (int x = 80; x < 150; ++x) {
            const auto pixel = image.pixel(x, y + top);
            QCOMPARE(qRed(pixel), qGreen(pixel));
            QCOMPARE(qGreen(pixel), qBlue(pixel));
        }
    page.revealLinks({});
    QCOMPARE(qGray(page.snapshot().pixel(90, 116 + top)), 255);
}

void DesktopTests::linkDiscoveryStrip_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("preset");
    QTest::newRow("light") << false << 1;
    QTest::newRow("dark") << true << 1;
    QTest::newRow("phone") << false << 3;
}

void DesktopTests::linkDiscoveryStrip()
{
    QFETCH(bool, dark);
    QFETCH(int, preset);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto chrome = headerfooter::presetLayout(headerfooter::Preset::Default);
    chrome.headerEnabled = chrome.footerEnabled = chrome.progressBar = false;
    auto saved = storage::readJson(fixture.paths.preferences());
    saved[headerfooter::presetKey] = "custom";
    saved[headerfooter::customKey] = headerfooter::toJson(chrome);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    QVERIFY(writeBook(fixture.directory.path(), "links.epub", test::linkBook()));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("links.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    const auto position = fixture.state().value("position");
    QVERIFY(!fixture.visible("scrubberLinks"));
    QVERIFY(!fixture.widget("linkDiscovery"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberLinks"));
    QVERIFY(!fixture.widget("linkDiscovery"));

    // The scrubber can still reveal links with neither reading strip enabled.
    QCOMPARE(page->topHeight() + page->bottomHeight(), 0);
    const auto link = fixture.coordinateQuery(
            fixture.directory.filePath("links.epub"), QRect{}, [](EngineDocument &document) {
                for (const auto &link : document.pageLinks())
                    if (document.linkDetails(link.source).label == "website"
                        && !link.rectangles.isEmpty())
                        return link.rectangles.first();
                return QRect{};
            });
    QVERIFY(!link.isEmpty());
    const int pad = ui::metrics::links::revealPadding + ui::metrics::control::border;
    const QRect region = link.adjusted(-pad, -pad, pad, pad);
    const auto linkPixels = [&] { return page->snapshot().copy(region); };
    const auto plain = linkPixels();
    QVERIFY(fixture.press("scrubberLinks"));
    QVERIFY(linkPixels() != plain);
    QVERIFY(!fixture.visible("readingMenuControlsTop") && !fixture.widget("linkDiscovery"));
    QVERIFY(fixture.click(page, QPoint(2, 2)));
    QTRY_COMPARE(linkPixels(), plain);
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QCOMPARE(fixture.state().value("position"), position);

    // Change the strip metrics while the overlay is hidden. Each reveal
    // must use the current strip rather than the previous one's geometry.
    for (bool top : { false, true }) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("scrubberLinks"));
        page->chrome = chrome;
        page->chrome.headerEnabled = top;
        page->chrome.footerEnabled = !top;
        page->chrome.headerSize = headerfooter::maximumSize;
        page->chrome.footerSize = headerfooter::smallSize;
        const int height = top ? page->topHeight() : page->bottomHeight();
        const int pixels = top ? page->headerTextPixels() : page->footerTextPixels();
        QVERIFY(height >= ui::interfaceLineHeight(ui::headerFooterFont(pixels)));
        QVERIFY(fixture.press("scrubberLinks"));
        QTRY_VERIFY(fixture.visible("linkDiscovery"));
        auto *bar = fixture.widget("linkDiscovery");
        auto *hint = qobject_cast<QLabel *>(fixture.widget("linkDiscoveryHint"));
        auto *exit = qobject_cast<QLabel *>(fixture.widget("linkDiscoveryExit"));
        QVERIFY(hint && exit && hint->isVisible() && exit->isVisible());
        const auto bounds = bar->parentWidget()->rect();
        QCOMPARE(bar->geometry(),
                 QRect(0, top ? 0 : bounds.height() - height, bounds.width(), height));
        QCOMPARE(hint->font().pixelSize(), pixels);
        QCOMPARE(exit->font().pixelSize(), pixels);
        QCOMPARE(exit->text(), strings::get("reader.tap_elsewhere_to_exit").toUpper());
        QVERIFY(ui::interfaceTextWidth(exit->text(), exit->font()) <= exit->width());
        QVERIFY(ui::interfaceTextWidth(hint->text(), hint->font()) <= hint->width());
        if (!top) {
            const auto key =
                    preset == 3 ? "reader.tap_revealed_link_short" : "reader.tap_revealed_link";
            QCOMPARE(hint->text(), strings::get(key).toUpper());
        }
        QCOMPARE(hint->palette().color(QPalette::WindowText),
                 bar->parentWidget()->palette().color(QPalette::WindowText));
        QVERIFY(bar->testAttribute(Qt::WA_TransparentForMouseEvents));
        QVERIFY(!fixture.visible("scrubberLinks"));
        QVERIFY(fixture.click(page, QPoint(2, 2)));
        QTRY_VERIFY(!fixture.visible("linkDiscovery"));
        QVERIFY(!fixture.visible("readingMenuControlsTop"));
        QCOMPARE(fixture.state().value("position"), position);
    }
    page->chrome = chrome;
}

// A reference with note markup only at its destination still needs a round tap target.
void DesktopTests::footnoteRevealTarget()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    auto files = test::linkBook();
    auto &first = files["OEBPS/first.xhtml"];
    first.replace(" ops:type='noteref'", "");
    first.replace(">short note</a>.", "><sup>1</sup></a>");
    QVERIFY(writeBook(fixture.directory.path(), "reveal.epub", files));
    const auto path = fixture.directory.filePath("reveal.epub");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));

    const auto links = fixture.coordinateQuery(
            path, QVector<PageLink>{}, [](EngineDocument &model) { return model.pageLinks(); });
    QVERIFY(!links.isEmpty());
    const auto &link = links.first();
    QCOMPARE(link.kind, LinkKind::Unresolved);
    QVERIFY(!link.rectangles.isEmpty());
    const auto rect = link.rectangles.first();
    QVERIFY(rect.width() < rect.height());
    // Tap beside the digit, outside the padded rectangle but inside the circle.
    const QPoint at(rect.right() + ui::px(6) + 2, rect.center().y() + page->topHeight());
    QVERIFY(at.x() < footnoteTarget(rect, ui::metrics::links::revealPadding).right());
    const auto plain = page->snapshot().pixel(at);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberLinks"));
    QVERIFY(fixture.press("scrubberLinks"));
    const auto revealed = page->snapshot().pixel(at);
    QVERIFY(revealed != plain);
    QTest::mousePress(page, Qt::LeftButton, Qt::NoModifier, at);
    QVERIFY(page->snapshot().pixel(at) != revealed);
    QTest::mouseRelease(page, Qt::LeftButton, Qt::NoModifier, at);
    QTRY_VERIFY(fixture.visible("linkPanel"));
}

// Checks the gray press on revealed links, release and cancellation, and holds and swipes in and after reveal mode.
void DesktopTests::revealedLinkPress_data()
{
    bookmarks_data();
}

void DesktopTests::revealedLinkPress()
{
    QFETCH(bool, dark);
    ReadingPage page(nullptr, [] { });
    page.rightClickAnnotations = true;
    page.resize(500, 600);
    page.setPalette(ui::readerPalette(page.palette(), dark));
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    const QRect note(100, 100, 8, 32), ordinary(100, 200, 150, 32);
    page.revealLinks({ note, ordinary }, { note });
    int holds = 0, taps = 0, swipes = 0, annotations = 0;
    page.held = [&](QPoint) { ++holds; };
    page.tapped = [&](QPoint) { ++taps; };
    page.swiped = [&](int) { ++swipes; };
    page.annotationRequested = [&] { ++annotations; };
    const int top = page.topHeight();
    for (const auto &rect : { note, ordinary }) {
        const QPoint at = rect.center() + QPoint(0, top);
        const auto before = page.snapshot();
        QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, at);
        const auto pressed = page.snapshot();
        const int idleGray = qGray(before.pixel(at)), pressedGray = qGray(pressed.pixel(at));
        QVERIFY(dark ? pressedGray > idleGray : pressedGray < idleGray);
        const QPoint other = (rect == note ? ordinary : note).center() + QPoint(0, top);
        QCOMPARE(pressed.pixel(other), before.pixel(other));
        // The hold timer compares event times, so a release this much
        // later completes the hold without waiting for the timer.
        QTest::lastMouseTimestamp += ui::metrics::lookup::holdMilliseconds + 50;
        QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, at);
        QCOMPARE(holds, 0);
        QCOMPARE(page.snapshot(), before);
    }
    QCOMPARE(taps, 2);
    const QPoint at = note.center() + QPoint(0, top);
    const auto idle = page.snapshot();
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, at);
    QTest::mouseMove(&page, at + QPoint(150, 0));
    QCOMPARE(page.snapshot(), idle);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, at + QPoint(150, 0));
    QCOMPARE(taps, 2);
    QCOMPARE(swipes, 0);
    QTest::mouseClick(&page, Qt::RightButton, Qt::NoModifier, at);
    QCOMPARE(annotations, 0);
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, at);
    page.cancelHold();
    QCOMPARE(page.snapshot(), idle);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, at);
    QCOMPARE(taps, 2);
    page.revealLinks({});
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, at);
    finishPageHold(&page);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, at);
    QCOMPARE(holds, 1);
}

// Checks footnote hit targets: circular boundaries, overlapping targets, exact-link priority and disabled modes.
void DesktopTests::footnoteHitTargets()
{
    const QVector<PageLink> links{ { "first", { QRect(100, 100, 8, 32) }, LinkKind::Footnote },
                                   { "second", { QRect(120, 100, 8, 32) }, LinkKind::Footnote },
                                   { "passage", { QRect(99, 91, 10, 8) }, LinkKind::Passage } };
    const auto hit = [&](QPoint point, const QString &mode = "footnotes") {
        return linkAtPoint(links, point, mode, 6).index;
    };
    QCOMPARE(footnoteTarget(links[0].rectangles[0], 6), QRectF(82, 94, 44, 44));
    QCOMPARE(hit(QPoint(82, 116)), 0);
    QCOMPARE(hit(QPoint(81, 116)), -1);
    QCOMPARE(hit(QPoint(83, 95)), -1); // Outside the circle, inside its bounding square.
    QCOMPARE(hit(QPoint(104, 116)), 0); // Direct taps win inside both circles.
    QCOMPARE(hit(QPoint(124, 116)), 1);
    QCOMPARE(hit(QPoint(113, 116)), 0);
    QCOMPARE(hit(QPoint(115, 116)), 1);
    QCOMPARE(hit(QPoint(143, 116)), 1);
    QCOMPARE(hit(QPoint(104, 96)), -1); // Disabled passage text blocks a nearby note.
    QCOMPARE(hit(QPoint(104, 96), "all"), 2);
    QCOMPARE(hit(QPoint(82, 116), "off"), -1);
    QCOMPARE(hit(QPoint(104, 116), "off"), -1);
    auto pending = links;
    pending[0].kind = LinkKind::Unresolved;
    QCOMPARE(linkAtPoint(pending, QPoint(82, 116), "all", 6, 6).index, 0);
    QCOMPARE(linkAtPoint(pending, QPoint(113, 116), "all", 6, 6).index, 0);
    QCOMPARE(linkAtPoint(pending, QPoint(115, 116), "all", 6, 6).index, 1);
    for (auto kind : { LinkKind::Passage, LinkKind::Website }) {
        pending[0].kind = kind;
        QCOMPARE(linkAtPoint(pending, QPoint(82, 116), "all", 6, 6).index, -1);
        QCOMPARE(linkAtPoint(pending, QPoint(94, 116), "all", 6, 6).index, 0);
    }
    // The clipped outlines touch x=149 and x=155. Padding must not let the
    // first link in document order steal the other outline's edge.
    QVector<PageLink> adjacent{ { "left", { QRect(100, 100, 50, 32) }, LinkKind::Passage },
                                { "right", { QRect(156, 100, 50, 32) }, LinkKind::Website },
                                { "below", { QRect(100, 138, 50, 32) }, LinkKind::Passage } };
    for (int order = 0; order < 2; ++order) {
        const auto revealed = [&](QPoint at) {
            return linkAtPoint(adjacent, at, "all", 6, 6).bounds;
        };
        QCOMPARE(revealed(QPoint(155, 116)), QRect(156, 100, 50, 32));
        QCOMPARE(revealed(QPoint(150, 116)), QRect(100, 100, 50, 32));
        QCOMPARE(revealed(QPoint(120, 137)), QRect(100, 138, 50, 32));
        QCOMPARE(revealed(QPoint(120, 132)), QRect(100, 100, 50, 32));
        QCOMPARE(linkAtPoint(adjacent, QPoint(155, 116), "all", 6).index, -1);
        std::reverse(adjacent.begin(), adjacent.end());
    }
    // The wider second reference is closer by its edge, despite its farther center.
    const QVector<PageLink> unequal{ { "narrow", { QRect(100, 100, 8, 60) }, LinkKind::Footnote },
                                     { "wide", { QRect(120, 100, 30, 60) }, LinkKind::Footnote } };
    QCOMPARE(linkAtPoint(unequal, QPoint(116, 130), "footnotes", 6).index, 1);
    const QVector<PageLink> wide{
        { "wide note", { QRect(100, 100, 120, 32) }, LinkKind::Footnote }
    };
    QVERIFY(!wide[0].circularTarget(wide[0].rectangles[0]));
    QCOMPARE(linkAtPoint(wide, QPoint(160, 98), "footnotes", 6).index, -1);
    QCOMPARE(linkAtPoint(wide, QPoint(160, 110), "footnotes", 6).index, 0);
}

void DesktopTests::directLinkFeedback_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("accurate") << 0;
    QTest::newRow("hybrid-fast") << 2;
}

// Checks the first frame after tapping an ordinary link in Footnotes only mode.
void DesktopTests::directLinkFeedback()
{
    QFETCH(int, mode);
    renderingMode::setOverride(mode);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(60000);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["annotation_interaction"] = "quick";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"].replace("<p>Visit a <a", "<p style='text-align:center'>Visit a <a");
    files["OEBPS/first.xhtml"].replace(" ops:type='noteref'", "");
    QVERIFY(writeBook(fixture.directory.path(), "direct-feedback.epub", files));
    const auto path = fixture.directory.path() + "/direct-feedback.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openedState = fixture.state();
    QCOMPARE(openedState.contains("book_fraction"), mode == 2);
    QVERIFY(!openedState.value("whole_book_ready").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));

    const auto passage = fixture.linkPoint(path, "later passage");
    QVERIFY(passage.x() > page->width() / 3 && passage.x() < 2 * page->width() / 3);
    const auto before = page->snapshot();
    QVERIFY(fixture.click(page, passage));
    QCOMPARE(page->snapshot().pixel(passage), before.pixel(passage));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));

    const auto note = fixture.linkPoint(path, "short note");
    QVERIFY(note.x() >= 0);
    const auto beforeNote = page->snapshot();
    QVERIFY(fixture.click(page, note));
    QCOMPARE(page->snapshot().pixel(note), beforeNote.pixel(note));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QVERIFY(page->snapshot().pixel(note) != beforeNote.pixel(note));
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    latePageTap(page, note);
    QTRY_VERIFY(fixture.visible("linkPanel"));

    // The same delayed tap on exposed paper only dismisses the footnote.
    auto *reader = fixture.window.readerWindow();
    const QPoint outside(page->width() * 3 / 4, page->height() * 3 / 4);
    QCOMPARE(reader->childAt(page->mapTo(reader, outside)), page);
    latePageTap(page, outside);
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), openedState.value("position"));
}

// Checks the direct link-tap choices: footnote and website routing, target sizes, page-tap priority and link reveal.
void DesktopTests::tappableLinks_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("hideHighlightLinks");
    for (bool dark : { false, true })
        for (bool hidden : { false, true })
            QTest::newRow(qPrintable(
                    QString("%1-%2").arg(dark ? "dark" : "light", hidden ? "hidden" : "shown")))
                    << dark << hidden;
}

// Checks direct taps and long presses in every link mode, with link discovery shown or hidden.
void DesktopTests::tappableLinks()
{
    QFETCH(bool, dark);
    QFETCH(bool, hideHighlightLinks);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    if (hideHighlightLinks) {
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences["disable_highlight_links"] = true;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QVERIFY(writeBook(fixture.directory.path(), "direct.epub", test::linkBook()));
    const auto path = fixture.directory.path() + "/direct.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = fixture.widget("readingPage");
    const auto origin = fixture.state().value("position");
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("tappable_links"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    const auto defaultNote = fixture.linkPoint(path, "short note");
    QVERIFY(defaultNote.x() >= 0);
    QVERIFY(fixture.click(page, defaultNote));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    for (const auto *mode : { "off", "footnotes", "all" }) {
        if (!fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(!fixture.visible("scrubberLinks"));
        QVERIFY(!fixture.visible("linkDiscovery"));
        QVERIFY(fixture.press("settingsControls"));
        auto *linkRow = fixture.widget("settingsTappableLinks");
        QVERIFY(linkRow);
        for (const auto *name : { "settingsPageNavigation", "settingsTapZones" }) {
            auto *neighbor = fixture.widget(name);
            QVERIFY(neighbor);
            QCOMPARE(linkRow->height(), neighbor->height());
            QCOMPARE(linkRow->font(), neighbor->font());
            QVERIFY(ui::ownLook(linkRow) == ui::ownLook(neighbor));
        }
        QVERIFY(fixture.press("settingsTappableLinks"));
        QTRY_VERIFY(fixture.visible("settingsTappableLinks_off"));
        QVERIFY(fixture.widget("settingsTappableLinks_footnotes")->y()
                < fixture.widget("settingsTappableLinks_all")->y());
        QVERIFY(fixture.widget("settingsTappableLinks_all")->y()
                < fixture.widget("settingsTappableLinks_off")->y());
        if (QString(mode) == "off") {
            QVERIFY(qobject_cast<QCheckBox *>(fixture.widget("settingsTappableLinks_footnotes"))
                            ->isChecked());
        }
        QVERIFY(fixture.press(qPrintable(QString("settingsTappableLinks_") + mode)));
        QTRY_VERIFY(!fixture.visible("settingsTappableLinksPopup"));
        // Disable page-turn taps so non-link taps can be tested without leaving this page.
        QVERIFY(fixture.press("settingsPageNavigation"));
        QTRY_VERIFY(fixture.visible("navigation_swipes_only"));
        QVERIFY(fixture.press("navigation_swipes_only"));
        QTRY_VERIFY(!fixture.visible("settingsPageNavigationPopup"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_COMPARE(
                storage::readJson(fixture.paths.preferences()).value("tappable_links").toString(),
                QString(mode));
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        for (const auto *label : { "short note", "website" }) {
            const auto point = fixture.linkPoint(path, label);
            QVERIFY(point.x() >= 0);
            QVERIFY(fixture.click(page, point));
            const bool follows = QString(mode) == "all"
                    || (QString(mode) == "footnotes" && QString(label) == "short note");
            if (follows) {
                const bool note = QString(label) == "short note";
                QTRY_VERIFY(fixture.visible(note ? "linkPanel" : "browserConfirmation"));
                QVERIFY(!fixture.visible("readingMenuControlsTop"));
                QVERIFY(fixture.press(note ? "linkClose" : "linkNo"));
            } else {
                QVERIFY(!fixture.visible("linkPanel"));
                QVERIFY(!fixture.visible("browserConfirmation"));
                if (fixture.visible("readingMenuControlsTop"))
                    QVERIFY(fixture.press("readingPage"));
            }
            QCOMPARE(fixture.state().value("position"), origin);
        }
        const auto outside = fixture.coordinateQuery(
                path, QPoint(-1, -1),
                [top = static_cast<ReadingPage *>(page)->topHeight()](EngineDocument &coordinates) {
                    for (const auto &link : coordinates.pageLinks())
                        if (coordinates.linkDetails(link.source).label == "short note") {
                            const auto r = link.rectangles.first();
                            return QPoint(r.center().x(), r.top() - 2 + top);
                        }
                    return QPoint(-1, -1);
                });
        QVERIFY(outside.x() >= 0);
        QVERIFY(fixture.click(page, outside));
        QVERIFY(!fixture.visible("linkPanel"));
        QCOMPARE(fixture.state().value("position"), origin);
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        // A long press keeps the connected selection menu in every mode.
        const auto note = fixture.linkPoint(path, "short note");
        QVERIFY(fixture.selectWord(page, note));
        QTRY_VERIFY(fixture.visible("selectionLink"));
        QVERIFY(fixture.press("selectionLink"));
        QTRY_VERIFY(fixture.visible("linkPanel"));
        QVERIFY(fixture.press("linkClose"));
        QTRY_VERIFY(!fixture.visible("linkPanel"));
        // Hiding discovery is independent of direct taps and long presses.
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
        QCOMPARE(fixture.visible("scrubberLinks"), !hideHighlightLinks);
        if (hideHighlightLinks) {
            QVERIFY(!fixture.visible("linkDiscovery"));
            QVERIFY(fixture.press("readingPage"));
        } else {
            QVERIFY(fixture.press("scrubberLinks"));
            QVERIFY(fixture.click(page, fixture.linkPoint(path, "website")));
            QTRY_VERIFY(fixture.visible("browserConfirmation"));
            QVERIFY(fixture.press("linkNo"));
        }
        QCOMPARE(fixture.state().value("position"), origin);
    }
    // Direct links also win over normal tap zones, but annotation mode keeps its input.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QTRY_VERIFY(fixture.visible("navigation_taps_and_swipes"));
    QVERIFY(fixture.press("navigation_taps_and_swipes"));
    QTRY_VERIFY(!fixture.visible("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.click(page, fixture.linkPoint(path, "short note")));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("linkClose"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(fixture.click(page, fixture.linkPoint(path, "short note")));
    QVERIFY(!fixture.visible("linkPanel"));
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    // A fresh reader restores the global choice.
    QVERIFY(writeBook(fixture.directory.path(), "second.epub", test::linkBook()));
    fixture.window.openBook(fixture.directory.path() + "/second.epub");
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.click(
            fixture.widget("readingPage"),
            fixture.linkPoint(fixture.directory.path() + "/second.epub", "short note")));
    QTRY_VERIFY(fixture.visible("linkPanel"));
}

// Checks a bookmark-corner link: a followed link keeps bookmarks, an unfollowed one toggles, and empty corner space toggles.
void DesktopTests::bookmarkCornerLinks_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("footnote");
    QTest::addColumn<bool>("unmarked");
    for (bool dark : { false, true })
        for (const auto *mode : { "off", "footnotes", "all" })
            for (bool footnote : { false, true })
                QTest::newRow(qPrintable(
                        QString("%1-%2-%3")
                                .arg(dark ? "dark" : "light", mode, footnote ? "note" : "website")))
                        << dark << QString(mode) << footnote << false;
    QTest::newRow("unmarked-note") << false << QString("footnotes") << true << true;
    QTest::newRow("unmarked-passage") << false << QString("footnotes") << false << true;
}

void DesktopTests::bookmarkCornerLinks()
{
    QFETCH(bool, dark);
    QFETCH(QString, mode);
    QFETCH(bool, footnote);
    QFETCH(bool, unmarked);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["tappable_links"] = mode;
    preferences["page_margins"] = QJsonObject{ { "margin_pixels", 24 },
                                               { "top_margin_pixels", 0 },
                                               { "bottom_margin_pixels", 24 } };
    preferences["last_text_layout"] =
            QJsonObject{ { "font_pixels", 36 }, { "text_alignment", "publisher" } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"] =
            QByteArray(
                    "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'>"
                    "<head><title>Corner link</title></head><body><p style='text-align:right!important;margin:0'>")
            + (footnote
                       ? "<a epub:type='noteref' href='Notes/foot%20notes.xhtml#short'>Corner link</a>"
                       : "<a href='https://example.org/book'>Corner link</a>")
            + "</p></body></html>";
    if (unmarked) {
        files["OEBPS/first.xhtml"].replace(" epub:type='noteref'", "");
        if (!footnote)
            files["OEBPS/first.xhtml"].replace("https://example.org/book",
                                               "second.xhtml#destination");
    }
    QVERIFY(writeBook(fixture.directory.path(), "corner.epub", files));
    const auto path = fixture.directory.path() + "/corner.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto point = fixture.linkPoint(path, "Corner link");
    QVERIFY2(
            page->bookmarkCorner().contains(point),
            qPrintable(
                    QString("Link at %1,%2 missed bookmark corner").arg(point.x()).arg(point.y())));
    const auto origin = fixture.state().value("position");
    const bool follows = mode == "all" || (mode == "footnotes" && footnote);
    const auto *panel = footnote ? "linkPanel" : "browserConfirmation";
    const auto *close = footnote ? "linkClose" : "linkNo";
    QVERIFY(fixture.click(page, point));
    if (follows) {
        QTRY_VERIFY(fixture.visible(panel));
        QCOMPARE(fixture.state().value("bookmark_count").toInt(), 0);
        QVERIFY(fixture.press(close));
        QTRY_VERIFY(!fixture.visible(panel));
    } else {
        QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
        QVERIFY(!fixture.visible(panel));
        QVERIFY(fixture.click(page, point));
        QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    }
    // The empty part of the corner still toggles a bookmark in every mode.
    const auto emptyCorner = page->bookmarkCorner().topRight() + QPoint(-ui::px(4), ui::px(4));
    QVERIFY(fixture.click(page, emptyCorner));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    if (follows) {
        // Link priority must also preserve an existing bookmark.
        QVERIFY(fixture.click(page, point));
        QTRY_VERIFY(fixture.visible(panel));
        QCOMPARE(fixture.state().value("bookmark_count").toInt(), 1);
        QVERIFY(fixture.press(close));
        QTRY_VERIFY(!fixture.visible(panel));
    }
    QVERIFY(fixture.click(page, emptyCorner));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QCOMPARE(fixture.state().value("position"), origin);
}

// Checks Publisher Fonts as the default through Defaults and the Text picker, and how a new book inherits it.
void DesktopTests::publisherFontDefault_data()
{
    bookmarks_data();
}
