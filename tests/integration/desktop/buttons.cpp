#include "app/reader/panels/choice_screen.h"
#include "app/reader/panels/choice.h"
#include "app/reader/navigation/link_panel.h"
#include "app/reader/settings/dialogs/field_chooser.h"
#include "app/about/acknowledgments.h"
#include "app/about/license_text.h"
#include "ui/controls/page_scrubber.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/notice_modal.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::buttonMapping_data()
{
    screenshotVariants();
}

void DesktopTests::buttonMapping()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const bool volume = preset == 3 || preset == 5;
    Fixture fixture(dark, false, false, true, false, false, [volume](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return true; };
        services.hardware.buttonControls = [volume] {
            return volume ? pageButtons::volume(3) : pageButtons::paging();
        };
    });
    selectPreview(fixture, preset);
    ::buttonMapping(fixture, {}, volume);
    const auto controls = volume ? pageButtons::volume(3) : pageButtons::paging();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    QSignalSpy reopened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(reopened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto initial = fixture.state().value("page").toInt();
    fixture.window.readerWindow()->physicalPageButton(controls.first().key, 1);
    QCoreApplication::processEvents();
    QCOMPARE(fixture.state().value("page").toInt(), initial);
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->physicalPageButton(controls.last().key, 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + 1);
    // A disabled reading button still pages Navigate in its native direction.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QTRY_VERIFY(scrubber->previewReady());
    const int selected = scrubber->selectedPage();
    fixture.window.readerWindow()->physicalPageButton(controls.first().key, 1);
    QTRY_COMPARE(scrubber->selectedPage(), selected + 1);
    QCOMPARE(fixture.state().value("page").toInt(), initial + 1);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(book);
    QTRY_VERIFY(fixture.window.readerWindow());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const int restored = fixture.state().value("page").toInt();
    fixture.window.readerWindow()->physicalPageButton(controls.first().key, 1);
    QCoreApplication::processEvents();
    QCOMPARE(fixture.state().value("page").toInt(), restored);
}

void DesktopTests::buttonMappingActions_data()
{
    QTest::addColumn<QString>("action");
    QTest::addColumn<int>("nativeDirection");
    QTest::addColumn<int>("expectedDirection");
    QTest::newRow("both-forward") << QString("next") << -1 << 1;
    QTest::newRow("previous") << QString("previous") << 1 << -1;
    QTest::newRow("none") << QString("none") << 1 << 0;
    QTest::newRow("native-inverted") << QString() << 1 << 1;
    QTest::newRow("native-rotated") << QString() << -1 << -1;
    QTest::newRow("invalid-default") << QString("unknown") << -1 << -1;
}

void DesktopTests::buttonMappingActions()
{
    QFETCH(QString, action);
    QFETCH(int, nativeDirection);
    QFETCH(int, expectedDirection);
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return true; };
        services.hardware.buttonControls = [] { return pageButtons::paging(); };
    });
    auto preferences = storage::readJson(fixture.paths.preferences());
    QJsonObject actions{ { "page_lower", "next" } };
    if (!action.isEmpty())
        actions["page_upper"] = action;
    preferences[pageButtons::preferenceKey] = actions;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.turnPage(1));
    const int initial = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->physicalPageButton(Qt::Key_F23, nativeDirection);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + expectedDirection);
    // Lower is independent of upper, including when both advance.
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->physicalPageButton(Qt::Key_F24, -1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + expectedDirection + 1);
}

void DesktopTests::buttonMappingFollowsRotation_data()
{
    QTest::addColumn<bool>("landscape");
    QTest::addColumn<bool>("rotated");
    QTest::addColumn<bool>("invert");
    QTest::addColumn<bool>("lowerAdvances");
    QTest::addColumn<bool>("assigned");
    QTest::addColumn<bool>("available");
    QTest::newRow("portrait") << false << false << true << false << true << true;
    QTest::newRow("inverted-portrait") << false << true << true << true << true << true;
    QTest::newRow("landscape-default") << true << false << false << false << true << true;
    QTest::newRow("inverted-landscape-default") << true << true << false << true << true << true;
    QTest::newRow("landscape-swapped") << true << false << true << true << true << true;
    QTest::newRow("inverted-landscape-swapped") << true << true << true << false << true << true;
    QTest::newRow("swapped-native") << true << false << true << true << false << true;
    QTest::newRow("no-buttons") << true << false << true << false << false << false;
}

void DesktopTests::buttonMappingFollowsRotation()
{
    QFETCH(bool, landscape);
    QFETCH(bool, rotated);
    QFETCH(bool, invert);
    QFETCH(bool, lowerAdvances);
    QFETCH(bool, assigned);
    QFETCH(bool, available);
    Fixture fixture(false, false, false, true, false, false,
                    [rotated, available](ReaderHostServices &services) {
                        services.hardware.pageButtons = [available] { return available; };
                        services.hardware.buttonControls = [available] {
                            return available ? pageButtons::paging() : pageButtons::Buttons{};
                        };
                        services.hardware.pageButtonsRotated = [rotated] { return rotated; };
                    });
    selectPreview(fixture, landscape ? 4 : 1);
    auto preferences = storage::readJson(fixture.paths.preferences());
    QJsonObject actions{ { pageButtons::invertLandscapeKey, invert } };
    if (assigned) {
        actions["page_upper"] = "next";
        actions["page_lower"] = "previous";
    }
    preferences[pageButtons::preferenceKey] = actions;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.turnPage(1));
    const int initial = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->physicalPageButton(Qt::Key_F24, -1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + (lowerAdvances ? 1 : -1));
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->physicalPageButton(Qt::Key_F23, 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial);
}

void DesktopTests::buttonMappingUnavailable()
{
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return false; };
        services.hardware.buttonControls = [] { return pageButtons::Buttons{}; };
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    auto *entry = fixture.widget("settingsButtonControls");
    QVERIFY(entry->isHidden());
    QVERIFY(revealSettingsOption(fixture, "settingsTapZones"));
    QVERIFY(!fixture.widget("settingsButtonControlsPopup"));
}

// Checks that page buttons and Page Up/Down page the open panel, not the book, and that nothing pages behind a notice.
void DesktopTests::hardwarePageButtons_data()
{
    QTest::addColumn<QString>("view");
    for (const auto *view :
         { "dictionary", "dictionary-choices", "footnote", "settings", "settings-fonts",
           "reading-fonts", "stats", "fields", "chapters", "bookmarks", "search", "acknowledgments",
           "license", "downloaded-dictionaries", "blocked-modal" })
        QTest::newRow(view) << QString::fromLatin1(view);
}

void DesktopTests::hardwarePageButtons()
{
    QFETCH(QString, view);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    if (view == "downloaded-dictionaries")
        fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QString opening = book;
    if (view == "stats") {
        // Stats keeps its own chapters, so it needs a book with more than
        // the 20 bars of one page of the sparse chart.
        QVERIFY(test::writeBook(fixture.directory.path(), "songs.epub", test::songbook(51)));
        opening = fixture.directory.filePath("songs.epub");
        auto saved = storage::readJson(fixture.paths.preferences());
        saved["dense_stats_chart"] = false;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(opening);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCoreApplication::processEvents();
    auto *reader = fixture.window.readerWindow();
    const auto position = fixture.state().value("position");
    const QString definition =
            QString("<p>A long definition with enough text to wrap and fill several pages.</p>")
                    .repeated(100);
    const char *counterName = nullptr;
    if (view.startsWith("dictionary")) {
        auto *panel = dynamic_cast<DictionaryPanel *>(fixture.widget("dictionary"));
        QVERIFY(panel);
        QVector<DictionaryChoice> choices;
        for (int i = 0; i < 35; ++i)
            choices.append({ QString::number(i), QString("Dictionary %1").arg(i) });
        panel->setChoices(choices);
        DictionaryResult result;
        result.received = result.restored = true;
        result.dictionary = "Dictionary 0";
        result.dictionaryId = "0";
        result.html = definition;
        panel->open("word", result, { 100, 100, 50, 40 });
        counterName = "dictionaryPages";
        if (view == "dictionary-choices") {
            QVERIFY(fixture.press("dictionarySelect"));
            counterName = "dictionaryChoicesPages";
        }
    } else if (view == "footnote") {
        auto *panel = dynamic_cast<LinkPanel *>(fixture.widget("linkPanel"));
        QVERIFY(panel);
        LinkDetails details;
        details.kind = LinkKind::Footnote;
        details.html = definition;
        details.target = "passage";
        panel->open(details, { 100, 100, 50, 40 });
        counterName = "linkPages";
    } else if (view == "settings" || view == "settings-fonts" || view == "downloaded-dictionaries"
               || view == "blocked-modal") {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press(view == "downloaded-dictionaries" ? "settingsDictionaries"
                                                                : "settingsSystem"));
        counterName =
                view == "downloaded-dictionaries" ? "dictionariesPage" : "settingsOptionsPage";
        if (view == "settings-fonts") {
            QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
            QVERIFY(fixture.press("settingsTheming"));
            QVERIFY(revealSettingsOption(fixture, "settingsUiFont"));
            QVERIFY(fixture.press("settingsUiFont"));
            counterName = "settingsFontPage";
        }
    } else if (view == "reading-fonts") {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationText"));
        QVERIFY(fixture.press("appearanceFont"));
        auto *choices = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
        QVERIFY(choices);
        QVector<Choice> fonts;
        for (int i = 0; i < 40; ++i)
            fonts.append({ QString("Font %1").arg(i), "Libron", QString("testFont%1").arg(i) });
        choices->showChoices("Font", fonts, {}, ChoiceScreen::Mode::Fonts);
        counterName = "fontPagerPage";
    } else if (view == "stats") {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("graphPage"), 30000);
        counterName = "graphPage";
    } else if (view == "fields") {
        // The list is made the first time a slot is chosen.
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationLayout"));
        QVERIFY(fixture.press("navigationLayout"));
        QVERIFY(fixture.press("headerFooter"));
        QTRY_VERIFY(fixture.visible("headerFooterView"));
        QVERIFY(fixture.press("headerFooterSlot0"));
        QTRY_VERIFY(fixture.visible("headerFooterChooser"));
        auto *fields =
                dynamic_cast<kobalt::reader::FieldChooser *>(fixture.widget("headerFooterChooser"));
        QVERIFY(fields);
        fields->setGeometry(reader->rect());
        fields->open(0, headerfooter::choosableFields[0], {}, {});
        fields->show();
        fields->raise();
        counterName = "headerFooterFieldsPage";
    } else if (view == "chapters") {
        auto *choices = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
        QVERIFY(choices);
        QVector<Choice> chapters;
        for (int i = 0; i < 50; ++i)
            chapters.append({ QString("Chapter %1").arg(i), QString::number(i),
                              QString("testChapter%1").arg(i) });
        choices->changed = {};
        choices->showChoices("Chapters", chapters);
        counterName = "contentsPage";
    } else if (view == "bookmarks") {
        auto *list = dynamic_cast<BookmarkList *>(fixture.widget("bookmarkList"));
        QVERIFY(list);
        QVector<BookmarkRow> rows;
        for (int i = 0; i < 40; ++i)
            rows.append({ QString::number(i), "Chapter", "Excerpt", {}, i });
        list->showBookmarks(rows);
        counterName = "bookmarkListPage";
    } else if (view == "search") {
        // Opening through the menu reserves the status bar before the dialog appears.
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
        QVERIFY(fixture.press("readingMenuSearchOpen"));
        QTRY_VERIFY(fixture.visible("searchQuery"));
        auto *search = dynamic_cast<SearchPanel *>(fixture.widget("search"));
        QVERIFY(search);
        SearchBatch batch;
        batch.done = true;
        for (int i = 0; i < 40; ++i)
            batch.hits.append(
                    { QString::number(i), QString::number(i + 1), "Before", "match", "after", i });
        search->append(batch, 100);
        counterName = "searchPage";
    } else {
        QVERIFY(!reader->findChild<QWidget *>("acknowledgments"));
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsAbout"));
        QVERIFY(fixture.press("openAcknowledgments"));
        QVERIFY(fixture.press("acknowledgmentsBack"));
        QVERIFY(fixture.press("openAcknowledgments"));
        auto *acknowledgments = dynamic_cast<Acknowledgments *>(fixture.widget("acknowledgments"));
        QVERIFY(acknowledgments);
        QVERIFY(acknowledgments->isVisible());
        if (view == "license") {
            QVERIFY(fixture.press("acknowledgment0"));
            for (auto *child : acknowledgments->findChildren<QWidget *>())
                if (auto *license = dynamic_cast<LicenseText *>(child))
                    license->setText(QString("A long license paragraph.\n\n").repeated(300));
            acknowledgments->resize(acknowledgments->width(), acknowledgments->height() - 1);
        }
        counterName = "acknowledgmentsPage";
    }
    // Dictionary rows redraw after their nested layout has resized.
    QCoreApplication::processEvents();
    auto *counter = reader->findChild<QLabel *>(counterName);
    QVERIFY(counter && counter->isVisible());
    auto *pager = dynamic_cast<ui::PagerBar *>(counter->parentWidget());
    QVERIFY(pager && pager->next->isEnabled());
    if (view == "search") {
        QSignalSpy turns(pager->next, &QPushButton::clicked);
        QVERIFY(fixture.press("searchOptions"));
        QTRY_VERIFY(fixture.visible("searchOptionsDialog"));
        auto *heading = fixture.widget("searchOptionsDialog")->findChild<QWidget *>("modalHeading");
        QVERIFY(heading && heading->isVisible());
        const auto center = heading->rect().center();
        const QPoint travel(heading->width() / 4, 0);
        QVERIFY(fixture.drag(heading, center + travel, center - travel));
        QVERIFY(fixture.visible("searchOptionsDialog"));
        QCOMPARE(turns.count(), 0);
        reader->pageButton(1);
        QCOMPARE(turns.count(), 0);
        QVERIFY(fixture.press("searchOptionsCancel"));
        QTRY_VERIFY(!fixture.visible("searchOptionsDialog"));
    }
    const auto initial = counter->text();
    if (view == "blocked-modal") {
        ui::NoticeModal notice(reader, { "", "Notice", {} }, { "OK", "testNoticeClose" });
        notice.show();
        notice.raise();
        reader->pageButton(1);
        QCOMPARE(counter->text(), initial);
        QCOMPARE(fixture.state().value("position"), position);
        notice.hide();
    }
    reader->pageButton(1);
    QTRY_VERIFY(counter->text() != initial);
    QCOMPARE(fixture.state().value("position"), position);
    reader->pageButton(-1);
    QTRY_COMPARE(counter->text(), initial);
    fixture.window.activateWindow();
    fixture.window.setFocus();
    QTest::keyClick(&fixture.window, Qt::Key_PageDown);
    QTRY_VERIFY(counter->text() != initial);
    QTest::keyClick(&fixture.window, Qt::Key_PageUp);
    QTRY_COMPARE(counter->text(), initial);
    QCOMPARE(fixture.state().value("position"), position);
}
