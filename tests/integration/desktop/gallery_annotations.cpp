#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::quickAnnotation_data()
{
    screenshotVariants();
}

void ScreenshotTests::quickAnnotation()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsAnnotationInteraction"));
    QVERIFY(fixture.press("settingsAnnotationInteraction"));
    QTRY_VERIFY(fixture.visible("settingsAnnotationInteraction_quick"));
    QVERIFY(capture(fixture, name + "-annotation-interaction-choices"));
    QVERIFY(fixture.press("settingsAnnotationInteraction_quick"));
    QTRY_VERIFY(!fixture.visible("settingsAnnotationInteractionPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuBookmarks"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("bookmarkListEmptyHint"));
    QVERIFY(capture(fixture, name + "-quick-annotation-empty"));
    QVERIFY(fixture.press("bookmarkListClose"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    auto *page = fixture.widget("readingPage");
    const auto points = fixture.wordPoints(4);
    QCOMPARE(points.size(), 4);
    const auto first = points[0], fourth = points[3];
    QVERIFY(first.x() >= 0 && fourth.x() >= 0);
    QVERIFY(fixture.drag(page, first, fourth, true));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(capture(fixture, name + "-quick-annotation-actions"));
}

void ScreenshotTests::directLinks_data()
{
    screenshotVariants();
}

void ScreenshotTests::directLinks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    captureBook = { { "title", "Links and footnotes" },
                    { "fixture", "offline EPUB with internal, external and footnote links" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    auto linkFiles = test::linkBook();
    linkFiles["OEBPS/first.xhtml"].replace(
            "<body>",
            "<body><p>Adjacent notes: <sup><a epub:type='noteref' href='Notes/foot%20notes.xhtml#short'>1</a>"
            " <a epub:type='noteref' href='Notes/foot%20notes.xhtml#long'>2</a></sup>.</p>");
    QVERIFY(writeBook(fixture.directory.path(), "links.epub", linkFiles));

    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/links.epub");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("scrubberLinks"));
    QVERIFY(capture(fixture, name + "-footnotes-tap-targets"));
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    auto *paper = fixture.widget("readingPage");
    QVERIFY(canvas && paper);
    for (const auto *label : { "1", "short note" }) {
        const auto local = fixture.linkPoint(fixture.directory.path() + "/links.epub", label);
        QVERIFY(local.x() >= 0);
        const auto at = canvas->mapFromScene(paper->mapTo(fixture.window.readerWindow(), local));
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        QVERIFY(capture(fixture,
                        name
                                + (QString(label) == "1" ? "-footnotes-circle-pressed"
                                                         : "-links-rectangle-pressed")));
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        QTRY_VERIFY(fixture.visible("linkPanel"));
        QVERIFY(fixture.press("linkClose"));
        QTRY_VERIFY(!fixture.visible("linkPanel"));
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("scrubberLinks"));
    }
    QVERIFY(fixture.click(fixture.widget("readingPage"), QPoint(2, 2)));
    for (const auto *mode : { "footnotes", "all" }) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsControls"));
        if (QString(mode) == "footnotes")
            QVERIFY(capture(fixture, name + "-tappable-links-settings"));
        QVERIFY(fixture.press("settingsTappableLinks"));
        QTRY_VERIFY(fixture.visible("settingsTappableLinks_off"));
        if (QString(mode) == "footnotes")
            QVERIFY(capture(fixture, name + "-tappable-links-choices"));
        QVERIFY(fixture.press(qPrintable(QString("settingsTappableLinks_") + mode)));
        QTRY_VERIFY(!fixture.visible("settingsTappableLinksPopup"));
        if (QString(mode) == "footnotes") {
            QVERIFY(revealSettingsOption(fixture, "settingsFootnoteDetection"));
            QVERIFY(capture(fixture, name + "-footnotes-detection-settings"));
            QVERIFY(fixture.press("settingsFootnoteDetection"));
            QTRY_VERIFY(fixture.visible("settingsFootnoteDetection_standard"));
            QVERIFY(capture(fixture, name + "-footnotes-detection-choices"));
            QVERIFY(fixture.press("settingsFootnoteDetection_standard"));
            QTRY_VERIFY(!fixture.visible("settingsFootnoteDetectionPopup"));
        }
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        QVERIFY(capture(fixture, name + "-tappable-links-" + mode));
    }
    const auto path = fixture.directory.path() + "/links.epub";
    auto *page = fixture.widget("readingPage");
    QVERIFY(page);
    const auto note = fixture.linkPoint(path, "short note");
    QVERIFY(note.x() >= 0);
    QVERIFY(fixture.click(page, note));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QVERIFY(capture(fixture, name + "-footnotes-preview"));
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    const auto longNote = fixture.linkPoint(path, "long note");
    QVERIFY(longNote.x() >= 0);
    QVERIFY(fixture.click(page, longNote));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QVERIFY(capture(fixture, name + "-footnotes-long-preview"));
    QVERIFY(fixture.press("linkNext"));
    QVERIFY(capture(fixture, name + "-footnotes-page-2"));
    QVERIFY(fixture.press("linkClose"));
    // A short screen can push the last links to the next page.
    const auto follow = [&](const QString &label) {
        auto point = fixture.linkPoint(path, label);
        for (int turn = 0; turn < 3 && point.x() < 0; ++turn) {
            fixture.window.readerWindow()->pageButton(1);
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
            point = fixture.linkPoint(path, label);
        }
        QVERIFY(point.x() >= 0);
        QVERIFY(fixture.click(page, point));
    };
    follow("missing passage");
    QTRY_VERIFY(fixture.visible("sectionConfirmation"));
    QVERIFY(capture(fixture, name + "-links-missing-anchor"));
    QVERIFY(fixture.press("sectionCancel"));
    QTRY_VERIFY(!fixture.visible("sectionConfirmation"));
    follow("website");
    QTRY_VERIFY(fixture.visible("browserConfirmation"));
    QVERIFY(capture(fixture, name + "-links-website"));
}
