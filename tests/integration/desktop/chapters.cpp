#include "app/reader/panels/choice_screen.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::printedPageNavigation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto files = test::engineBook(false, 3, 12);
    files["OEBPS/toc.ncx"].replace(
            "</ncx>",
            "<pageList><pageTarget type='front' value='14'>"
            "<navLabel><text>xiv</text></navLabel><content src='c3.xhtml#kobo.10.1'/>"
            "</pageTarget><pageTarget type='normal' value='42'><navLabel><text>42</text></navLabel>"
            "<content src='c2.xhtml#kobo.10.1'/></pageTarget></pageList></ncx>");
    QVERIFY(writeBook(fixture.directory.path(), "printed.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("printed.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_COMPARE(labelText(fixture, "chapter0Page"), QString("1"));
    QVERIFY(fixture.press("contentsMore"));
    QVERIFY(!fixture.visible("contentsShowLandmarks"));
    QVERIFY(fixture.press("contentsShowPrinted"));
    QVERIFY(fixture.press("printedPageKey3"));
    QVERIFY(!fixture.widget("printedPageGo")->isEnabled());
    QVERIFY(fixture.press("printedPageKey1"));
    QVERIFY(fixture.widget("printedPageGo")->isEnabled());
    QVERIFY(fixture.press("printedPageGo"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 2"));
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(fixture.press("contentsMore"));
    QTRY_VERIFY(fixture.visible("contentsShowPrinted"));
    QVERIFY(fixture.press("contentsShowPrinted"));
    QTRY_VERIFY(fixture.visible("printedOtherLabels"));
    QVERIFY(fixture.press("printedOtherLabels"));
    QTRY_COMPARE(labelText(fixture, "printedPage0Title"), QString("xiv"));
    QVERIFY(fixture.press("printedPage0"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 3"));

    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsPublisherPageNumbers"));
    QVERIFY(fixture.press("settingsPublisherPageNumbers"));
    // Apply a layout change together with the label change. The previous
    // jump still returns to the exact passage marked 42.
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsHideNonlinearFragments"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences())
                        .value("publisher_page_numbers")
                        .toBool());
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_COMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
                 strings::get("reader.return_page").arg(42));
    QVERIFY(fixture.press("navigationChapters"));
    // Chapter three starts before its own marker, so it inherits 42.
    QTRY_COMPARE(labelText(fixture, "chapter2Page"), QString("42"));
    QTRY_COMPARE(labelText(fixture, "chapter0Page"), strings::get("reader.screen_number").arg(1));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(labelText(fixture, "graphChapterPosition").startsWith("Screen "));
}

void DesktopTests::illustratedNavigation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    ::illustratedNavigation(fixture);
}

void DesktopTests::mainTextBoundaries_data()
{
    QTest::addColumn<QString>("filename");
    QTest::newRow("manual") << QString("nested-chapters.epub");
    QTest::newRow("guide") << QString("guided.epub");
    QTest::newRow("semantics") << QString("semantic.epub");
}

// Bookmarks the main text from Chapters and checks automatic, reset and resume positions.
void DesktopTests::mainTextBoundaries()
{
    QFETCH(QString, filename);
    renderingMode::setOverride(0);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
        services.display.presentation = [](QWidget *) {
            return std::make_unique<test::HostPresentation>(
                    std::make_shared<test::SleepPresentationState>());
        };
    });
    QVERIFY(fixture.prepared);
    auto options = storage::readJson(fixture.paths.preferences());
    sleep::setDesign(options, sleep::Design::Page);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), options));
    selectPreview(fixture, 1);
    QVERIFY(createBook(fixture.directory.path(), filename));
    const auto path = fixture.directory.filePath(filename);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().contains("main_page_label"));
    const bool nested = filename.startsWith("nested");
    // The opening frame can arrive before the background word count.
    QTRY_VERIFY_WITH_TIMEOUT(
            fixture.state().value("word_counts").toObject().value("main_words").toInt() > 0, 10000);
    const auto initial = fixture.state();
    const auto words = initial.value("word_counts").toObject();
    QCOMPARE(words.value("main_words").toInt(), nested ? words.value("total_words").toInt() : 3152);
    QCOMPARE(initial.value("main_first_page").toInt() == 0, nested);
    QCOMPARE(initial.value("main_page_label").toString(), nested ? QString("1") : QString("I"));
    if (filename == "semantic.epub") {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        // The two anchors enclose 35 paragraphs of 3 x 30 words and one two-word heading.
        QTRY_COMPARE(
                labelText(fixture, "graphBookWords"),
                strings::get("stats.main_words").arg(strings::get("stats.words").arg("3,152")));
        const auto mainPagesLeft = initial.value("main_last_page").toInt()
                - initial.value("main_first_page").toInt() + 1;
        QCOMPARE(labelText(fixture, "graphBookFigure").toInt(), mainPagesLeft);
        const auto main = fixture.window.readerWindow()->powerScreenSnapshot();
        QVERIFY(!main.image.isNull() && !main.remaining.isEmpty());
        QCOMPARE(main.remaining, strings::get("sleep.time_left").arg(main.details.left));
        QVERIFY(fixture.press("graphWordScope"));
        QCOMPARE(labelText(fixture, "statsWordScopeTitle"),
                 strings::get("stats.count_words_in_title"));
        QVERIFY(fixture.press("statsWordVolume"));
        QTRY_VERIFY(!fixture.widget("statsWordScopePopup"));
        QCOMPARE(labelText(fixture, "graphBookFigure").toInt(), initial.value("pages").toInt());
        QTRY_COMPARE(
                labelText(fixture, "graphBookWords"),
                strings::get("stats.volume_words").arg(strings::get("stats.words").arg("8,106")));
        QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
        QCOMPARE(
                storage::readJson(fixture.paths.preferences()).value("stats_word_scope").toString(),
                QString("volume"));
        const auto volume = fixture.window.readerWindow()->powerScreenSnapshot();
        QVERIFY(!volume.image.isNull() && !volume.remaining.isEmpty());
        QVERIFY(volume.remaining != main.remaining);
        QCOMPARE(volume.remaining, strings::get("sleep.time_left").arg(volume.details.left));
        QVERIFY(fixture.press("graphWordScope"));
        QTRY_VERIFY(fixture.visible("statsWordMain"));
        QVERIFY(fixture.press("statsWordMain"));
        QTRY_VERIFY(!fixture.widget("statsWordScopePopup"));
        QCOMPARE(labelText(fixture, "graphBookFigure").toInt(), mainPagesLeft);
        QTRY_COMPARE(
                labelText(fixture, "graphBookWords"),
                strings::get("stats.main_words").arg(strings::get("stats.words").arg("3,152")));
        QVERIFY(fixture.press("readingPage"));
    }
    const auto chapters = [&] {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationChapters"));
        QVERIFY(fixture.press("navigationChapters"));
        QTRY_VERIFY(fixture.visible("contents"));
    };
    const auto mark = [&](const char *row, const char *action) {
        auto *button = fixture.widget(row);
        QVERIFY(button && button->isVisible());
        QTest::mousePress(button, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("chapterActions"));
        QTest::mouseRelease(button, Qt::LeftButton);
        QVERIFY(fixture.press(action));
        QTRY_VERIFY(!fixture.visible("chapterActions") && !fixture.state().value("busy").toBool());
        QVERIFY(fixture.visible("contents"));
    };
    const auto checkScopeFromChapters = [&](bool expected) {
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        QCOMPARE(fixture.visible("graphWordScope"), expected);
        const auto key = expected ? "main_words" : "total_words";
        QTRY_VERIFY_WITH_TIMEOUT(
                fixture.state().value("word_counts").toObject().value(key).toInt() > 0, 10000);
        const int count = fixture.state().value("word_counts").toObject().value(key).toInt();
        QTRY_COMPARE(labelText(fixture, "graphBookWords"),
                     strings::get(expected ? "stats.main_words" : "stats.volume_words")
                             .arg(strings::get("stats.words").arg(strings::count(count))));
        QVERIFY(fixture.press("navigationChapters"));
        QTRY_VERIFY(fixture.visible("contents"));
    };
    chapters();
    checkScopeFromChapters(!nested);
    const char *middle = nested ? "chapter2" : "chapter1";
    mark(middle, "markStart");
    checkScopeFromChapters(true);
    QCOMPARE(fixture.state().value("main_last_page"), initial.value("main_last_page"));
    mark(nested ? "chapter3" : "chapter2", "markEnd");
    QTRY_COMPARE(fixture.state().value("main_last_page").toInt(),
                 initial.value("pages").toInt() - 1);
    mark(middle, "markEnd");
    QTRY_VERIFY(fixture.state().value("main_first_page").toInt() > 0);
    QTRY_VERIFY(fixture.widget(middle)->accessibleName().contains(
            strings::get("chapter_contents.both")));
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("main_words").toInt(), 2702);
    const auto relative = fixture.state();
    QVERIFY(relative.value("main_last_page").toInt() > relative.value("main_first_page").toInt());
    QVERIFY(relative.value("main_last_page").toInt() < relative.value("pages").toInt() - 1);
    QCOMPARE(relative.value("position"), initial.value("position"));
    QCOMPARE(relative.value("main_page_label").toString(), QString("I"));
    if (!nested)
        QVERIFY(relative.value("main_first_page").toInt()
                < initial.value("main_first_page").toInt());
    const auto later = nested ? "chapter3" : "chapter2";
    mark(later, "markStart");
    const auto moved = fixture.state().value("main_text_marks").toObject();
    QCOMPARE(moved.value("start").toObject().value("index").toInt(), nested ? 3 : 2);
    QVERIFY(!moved.contains("end"));
    QCOMPARE(fixture.state().value("main_last_page"), initial.value("main_last_page"));
    QCOMPARE(fixture.state().value("position"), initial.value("position"));
    mark(middle, "markStart");
    mark(middle, "markEnd");
    mark("chapter0", "markStart");
    QTRY_COMPARE(fixture.state().value("main_first_page").toInt(), 0);
    QVERIFY(fixture.state().value("main_text_marks").toObject().contains("end"));
    mark(middle, "markStart");
    QVERIFY(!fixture.state().value("main_text_marks").toObject().contains("end"));
    QCOMPARE(fixture.state().value("main_last_page"), initial.value("main_last_page"));
    mark(middle, "markEnd");
    QVERIFY(fixture.press(middle));
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("1"));
    chapters();
    QVERIFY(fixture.press(nested ? "chapter3" : "chapter2"));
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("I"));
    QCOMPARE(fixture.state().value("main_percent").toInt(), 100);
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->pageButton(-1);
    QTRY_COMPARE(fixture.state().value("page"), relative.value("main_last_page"));
    QCOMPARE(fixture.state().value("main_percent").toInt(), 100);
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->pageButton(1);
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("I"));
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->pageButton(1);
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("II"));
    const auto appendix = fixture.state().value("position");
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(fixture.state().value("main_text_marks").toObject().isEmpty());
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 30000);
    QTRY_COMPARE(fixture.state().value("position"), appendix);
    QCOMPARE(fixture.state().value("main_page_label").toString(), QString("II"));
    const int oldPages = fixture.state().value("pages").toInt();
    selectPreview(fixture, 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("pages").toInt() != oldPages);
    QCOMPARE(fixture.state().value("main_percent").toInt(), 100);
    selectPreview(fixture, 1);
    QTRY_COMPARE(fixture.state().value("pages").toInt(), oldPages);
    chapters();
    mark(nested ? "chapter3" : "chapter2", "resetStart");
    mark(nested ? "chapter3" : "chapter2", "resetEnd");
    QTRY_COMPARE(fixture.state().value("main_first_page"), initial.value("main_first_page"));
    QTRY_COMPARE(fixture.state().value("main_last_page"), initial.value("main_last_page"));
    checkScopeFromChapters(!nested);
    if (nested) {
        QVERIFY(fixture.press("chapter3"));
        QTRY_VERIFY(!fixture.visible("contents") && !fixture.state().value("busy").toBool());
        test::skipPageTurnWindow();
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsSecondaryNumbers"));
        QVERIFY(fixture.press("settingsSecondaryNumbers"));
        QVERIFY(fixture.press("settingsSecondaryNumbers_prefixed"));
        QVERIFY(fixture.press("settingsClose"));
        QVERIFY(createBook(fixture.directory.path(), "guided.epub"));
        fixture.window.openBook(fixture.directory.filePath("guided.epub"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 4, 30000);
        QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("F1"));
        chapters();
        mark("chapter1", "markEnd");
        QVERIFY(fixture.press("chapter2"));
        QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("B1"));

        const struct
        {
            const char *option;
            const char *label;
        } lowercaseStyles[] = { { "settingsSecondaryNumbers_roman", "i" },
                                { "settingsSecondaryNumbers_letters", "a" } };

        for (const auto &style : lowercaseStyles) {
            if (!fixture.visible("readingMenuSettings"))
                QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("readingMenuSettings"));
            QVERIFY(fixture.press("settingsSystem"));
            QVERIFY(revealNitpick(fixture, "settingsSecondaryNumbers"));
            QVERIFY(fixture.press("settingsSecondaryNumbers"));
            QVERIFY(fixture.press(style.option));
            QVERIFY(fixture.press("settingsClose"));
            QTRY_VERIFY(!fixture.visible("settingsPanel")
                        && !fixture.state().value("busy").toBool());
            if (!fixture.visible("navigationChapters"))
                QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("navigationChapters"));
            for (const auto *name : { "chapter0Page", "chapter2Page" }) {
                QTRY_COMPARE(labelText(fixture, name), QString(style.label));
                QCOMPARE(fixture.widget(name)->font().capitalization(), QFont::MixedCase);
            }
            QVERIFY(fixture.press("contentsClose"));
            QTRY_VERIFY(!fixture.visible("contents"));
        }
    }
}

// Fast can resolve anchors in another spine item without laying out the whole book.
void DesktopTests::mainTextChapterAnchors()
{
    renderingMode::setOverride(1);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
    });
    QVERIFY(createBook(fixture.directory.path(), "boundary-anchors.epub"));
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("boundary-anchors.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(fixture.state().value("main_first_page").toInt() > 0);
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("I"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter3"));
    auto *chooser = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
    QVERIFY(chooser);
    // Both requests reach the worker before either reply reaches the UI.
    chooser->boundaryRequested(2);
    chooser->boundaryRequested(3);
    QTRY_VERIFY(fixture.visible("chapterActions"));
    auto *actionMenu = fixture.widget("chapterActions");
    auto *heading = actionMenu->findChild<QWidget *>("actionMenuHeader");
    QVERIFY(heading);
    QTRY_COMPARE(heading->accessibleName(), QString("Body"));
    QTest::mouseClick(actionMenu, Qt::LeftButton, {}, QPoint(3, 3));
    QTRY_VERIFY(!fixture.visible("chapterActions"));
    const auto unavailable = [&](const char *name, const char *action) {
        auto *row = fixture.widget(name);
        QVERIFY(row && row->isVisible());
        QTest::mousePress(row, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("chapterActions"));
        QTest::mouseRelease(row, Qt::LeftButton);
        QVERIFY(fixture.visible(action));
        QVERIFY(!fixture.widget(action)->isEnabled());
        const int startY = fixture.widget("markStart")->y();
        const int endY = fixture.widget("markEnd")->y();
        QVERIFY(startY < endY);
        for (const char *restore : { "resetStart", "resetEnd" })
            if (fixture.visible(restore))
                QVERIFY(fixture.widget(restore)->y() > endY);
        QTest::mouseClick(fixture.widget("chapterActions"), Qt::LeftButton, {}, QPoint(3, 3));
        QTRY_VERIFY(!fixture.visible("chapterActions"));
    };
    // The exclusive end of the preceding entry is exactly the detected start.
    // Both entries are in the same spine item, outside the current chapter window.
    unavailable("chapter2", "markEnd");
    unavailable("chapter4", "markStart");
    for (const char *action : { "markStart", "markEnd" }) {
        auto *row = fixture.widget("chapter3");
        QTest::mousePress(row, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("chapterActions"));
        QTest::mouseRelease(row, Qt::LeftButton);
        QVERIFY(fixture.press(action));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    QTRY_VERIFY(fixture.state()
                        .value("main_text_marks")
                        .toObject()
                        .value("end")
                        .toObject()
                        .contains("anchor"));
    unavailable("chapter2", "markEnd");
    unavailable("chapter4", "markStart");
    const auto marks = fixture.state().value("main_text_marks").toObject();
    const auto start = marks.value("start").toObject().value("anchor").toString();
    const auto after = marks.value("end").toObject().value("anchor").toString();
    QCOMPARE(start, QString("/body/DocFragment[3]/body[1]/p[11]"));
    QCOMPARE(after, QString("/body/DocFragment[3]/body[1]/p[21]"));
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("main_words").toInt(), 900);
    QVERIFY(fixture.press("chapter3"));
    QTRY_COMPARE(fixture.state().value("main_page_label").toString(), QString("1"));
    QVERIFY(fixture.state().contains("book_fraction"));
    QVERIFY(!fixture.state().value("whole_book_ready").toBool());
    // A checkpoint from an older reader can end exactly at the detected start.
    const auto identity = fixture.state().value("book").toString();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    auto saved = storage::readBookState(fixture.paths, identity).object;
    auto badEnd = marks.value("end").toObject();
    badEnd["anchor"] = start;
    saved["main_text_marks"] = QJsonObject{ { "end", badEnd } };
    QVERIFY(storage::writeBookState(fixture.paths, identity, saved));
    fixture.window.openBook(fixture.directory.filePath("boundary-anchors.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(fixture.state().value("main_text_marks").toObject().isEmpty());
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("main_words").toInt(), 900);
}

void DesktopTests::mainTextHybridRanges_data()
{
    QTest::addColumn<bool>("rtl");
    QTest::addColumn<bool>("body");
    QTest::newRow("front-matter-only") << true << false;
    QTest::newRow("main-text-ltr") << false << true;
    QTest::newRow("main-text-rtl") << true << true;
}

void DesktopTests::mainTextHybridRanges()
{
    QFETCH(bool, rtl);
    QFETCH(bool, body);
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(60000);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
    });
    selectPreview(fixture, 4);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["two_columns_landscape"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    const auto section = [](QByteArray type, int words) {
        return test::publisherHtml("<section epub:type='" + type + "'><p>"
                                   + QByteArray("word ").repeated(words) + "</p></section>");
    };
    auto files = test::publisherPackage(
            "en", "Boundaries",
            { { "first.xhtml", section("frontmatter", 600) },
              { "second.xhtml", section(body ? "bodymatter" : "frontmatter", 300) } },
            "<itemref idref='first.xhtml'/><itemref idref='second.xhtml'/>");
    if (rtl)
        files["book.opf"].replace("<spine>", "<spine page-progression-direction='rtl'>");
    QVERIFY(writeBook(fixture.directory.path(), "bounds.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("bounds.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("total_words").toInt(), 900);
    const auto state = fixture.state();
    QVERIFY(state.contains("book_fraction") && !state.value("whole_book_ready").toBool());
    QCOMPARE(state.value("columns").toInt(), 2);
    QCOMPARE(state.value("page_progression_rtl").toBool(), rtl);
    QCOMPARE(state.value("word_counts").toObject().value("main_words").toInt(), body ? 300 : 900);
    QCOMPARE(state.value("main_page_label").toString(), body ? QString("I") : QString("1"));
}

// Calibre splits a long chapter over several files and lists only the first.
void DesktopTests::mainTextSplitChapterEnd()
{
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
    });
    const auto paragraph = [](int words) {
        QByteArray text = "<p>word";
        for (int i = 1; i < words; ++i)
            text += " word";
        return text + "</p>";
    };
    test::BookFiles files;
    files["c1.xhtml"] = test::publisherHtml(paragraph(30));
    files["c1-split.xhtml"] =
            test::publisherHtml(paragraph(40) + "<pre>" + QByteArray(4096, ' ') + "</pre>");
    files["c2.xhtml"] = test::publisherHtml(paragraph(50));
    files["nav.xhtml"] =
            test::publisherHtml("<nav epub:type='toc'><ol><li><a href='c1.xhtml'>One</a></li>"
                                "<li><a href='c2.xhtml'>Two</a></li></ol></nav>");
    files = test::publisherPackage(
            "en", "Split chapter", files,
            "<itemref idref=\"c1.xhtml\"/><itemref idref=\"c1-split.xhtml\"/>"
            "<itemref idref=\"c2.xhtml\"/>");
    files["book.opf"].replace("id=\"nav.xhtml\"", "id=\"nav.xhtml\" properties=\"nav\"");
    QVERIFY(writeBook(fixture.directory.path(), "split.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("split.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("main_words").toInt(), 120);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter0"));
    auto *row = fixture.widget("chapter0");
    QTest::mousePress(row, Qt::LeftButton);
    QTRY_VERIFY(fixture.visible("chapterActions"));
    QTest::mouseRelease(row, Qt::LeftButton);
    QVERIFY(fixture.press("markEnd"));
    QTRY_VERIFY(!fixture.visible("chapterActions") && !fixture.state().value("busy").toBool());
    // The unlisted second file is part of chapter One, not back matter.
    QTRY_COMPARE(fixture.state().value("word_counts").toObject().value("main_words").toInt(), 70);
}

void DesktopTests::chapterGroups_data()
{
    variants();
}

void DesktopTests::chapterGroups()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    ::chapterGroups(fixture);
}
