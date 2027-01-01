#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/caption_button.h"
#include "fixture.h"

namespace desktop_tests {
void swipeChoices(Fixture &fixture, const QString &name)
{
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    if (!name.isEmpty())
        capturePages(fixture, name + "-swipe-controls", "settingsOptions");
    auto *hold = fixture.widget("readingPage")->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(hold);
    QCOMPARE(hold->interval(), 500);
    const auto initial = storage::readJson(fixture.paths.preferences());
    int previous = 500;
    for (const int duration : { 750, 1000, 1500, 500 }) {
        QVERIFY(revealSettingsOption(fixture, "settingsLongPress"));
        QVERIFY(fixture.press("settingsLongPress"));
        QTRY_VERIFY(fixture.visible("settingsLongPressPopup"));
        QVERIFY(fixture.widget(qPrintable(QString("settingsLongPress_%1").arg(previous)))
                        ->property("checked")
                        .toBool());
        if (!name.isEmpty() && duration == 750)
            QVERIFY(capture(fixture, name + "-long-press-duration"));
        QVERIFY(fixture.press(qPrintable(QString("settingsLongPress_%1").arg(duration))));
        QTRY_VERIFY(!fixture.visible("settingsLongPressPopup"));
        QCOMPARE(hold->interval(), duration);
        QCOMPARE(storage::readJson(fixture.paths.preferences()).value("long_press_duration_ms"),
                 initial.value("long_press_duration_ms"));
        previous = duration;
    }
    QVERIFY(revealSettingsOption(fixture, "settingsPageNavigation"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QTRY_VERIFY(fixture.visible("settingsPageNavigationPopup"));
    auto *popup = static_cast<ui::ModalOverlay *>(fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(popup->rect().contains(popup->card()->geometry()));
    auto *modes = dynamic_cast<ui::RadioList *>(fixture.widget("settingsPageNavigationChoices"));
    auto *reverse = dynamic_cast<ui::DescribedOption *>(fixture.widget("reverseSwipeDirection"));
    QVERIFY(modes && reverse);
    QVERIFY(fixture.revealCardRow(reverse));
    QVERIFY(popup->rect().contains(popup->card()->geometry()));
    const QRect checkboxBounds(reverse->mapTo(popup->card(), QPoint()), reverse->size());
    QVERIFY(popup->card()->rect().contains(checkboxBounds));
    QCOMPARE(reverse->presentation().indicator, ui::DescribedOption::Indicator::Square);
    QCOMPARE(reverse->text(), strings::get("settings.reverse_swipe_direction"));
    QVERIFY(fixture.revealCardRow(modes));
    QVERIFY(fixture.widget("navigation_taps_and_swipes")->property("checked").toBool());
    QVERIFY(!reverse->isChecked());
    if (!name.isEmpty())
        capturePages(fixture, name + "-page-navigation", "settingsPageNavigationPopup");
    QVERIFY(fixture.press("navigation_taps_only"));
    QTRY_VERIFY(!fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QVERIFY(fixture.press("reverseSwipeDirection"));
    QVERIFY(fixture.visible("settingsPageNavigationPopup"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("reverse_page_swipes"),
             initial.value("reverse_page_swipes"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("page_navigation"),
             initial.value("page_navigation"));
    QVERIFY(fixture.widget("navigation_taps_only")->property("checked").toBool());
    QVERIFY(fixture.widget("reverseSwipeDirection")->property("checked").toBool());
    if (!name.isEmpty())
        capturePages(fixture, name + "-swipe-direction-taps-only", "settingsPageNavigationPopup");
    QVERIFY(fixture.press("navigation_swipes_only"));
    QTRY_VERIFY(!fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QVERIFY(fixture.widget("reverseSwipeDirection")->property("checked").toBool());
    QVERIFY(fixture.press("reverseSwipeDirection"));
    QVERIFY(!fixture.widget("reverseSwipeDirection")->property("checked").toBool());
    QVERIFY(fixture.press("navigation_swipes_only"));
    QTRY_VERIFY(!fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("long_press_duration_ms").toInt(),
             500);
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences())
                         .value("reverse_page_swipes")
                         .toBool(true));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("page_navigation").toString(),
             QString("swipes_only"));
}

void illustratedNavigation(Fixture &fixture, const QString &variant)
{
    auto files = test::engineBook(true, 18, 12);
    auto &opf = files["OEBPS/book.opf"];
    opf.replace("version=\"2.0\"", "version=\"3.0\"");
    opf.replace(
            "</manifest>",
            "<item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'/>"
            "<item id='label' href='label.png' media-type='image/png'/></manifest>");
    files["OEBPS/label.png"] = files.value("OEBPS/colors.png");
    files["OEBPS/nav.xhtml"] = test::publisherHtml(
            "<nav epub:type='toc'><ol><li><a href='c1.xhtml'><img src='label.png' alt='Map of the coast'/></a></li>"
            "<li><a href='c2.xhtml'>The crossing</a></li><li><a href='c3.xhtml'>Low tide</a></li>"
            "<li><a href='c4.xhtml'><img src='label.png' alt='The estuary'/></a></li>"
            "<li><a href='c5.xhtml'><img src='label.png' alt='Harbour chart'/></a></li>"
            "<li><a href='c6.xhtml'>The soundings</a></li><li><a href='c7.xhtml'>Fog</a></li>"
            "<li><a href='c8.xhtml'><img src='label.png' alt='The old lighthouse'/></a></li>"
            "<li><a href='c9.xhtml'>The harbour pilot</a></li><li><a href='c10.xhtml'>Shoal water</a></li>"
            "<li><a href='c11.xhtml'><img src='label.png' alt='The night watch'/></a></li>"
            "<li><a href='c12.xhtml'>First light</a></li><li><a href='c13.xhtml'>Offshore</a></li>"
            "<li><a href='c14.xhtml'><img src='label.png' alt='The islands'/></a></li>"
            "<li><a href='c15.xhtml'>The return passage</a></li>"
            "<li><a href='c16.xhtml'><img src='label.png' alt='Harbour lights'/></a></li>"
            "<li><a href='c17.xhtml'><img src='label.png' alt='Landfall'/></a></li>"
            "<li><a href='c18.xhtml'>References</a></li></ol></nav>"
            "<nav epub:type='page-list'><ol><li><a href='c1.xhtml'>xiv</a></li><li><a href='c2.xhtml'>42</a></li></ol></nav>"
            "<nav epub:type='landmarks'><ol><li><a epub:type='bodymatter' href='c1.xhtml'>Start of text</a></li>"
            "<li><a epub:type='bibliography' href='c18.xhtml#kobo.10.1'>Bibliography</a></li></ol></nav>");
    files["OEBPS/c2.xhtml"] = test::publisherHtml(
            "<p><span><img src='label.png' alt='Map of the crossing'/></span></p>");
    QVERIFY(writeBook(fixture.directory.path(), "illustrated.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("illustrated.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationChapters"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_COMPARE(labelText(fixture, "chapter0Title"), QString("Map of the coast"));
    auto *preview = fixture.widget("chapter0Image");
    auto *nextPage = fixture.widget("chapter2Page");
    QVERIFY(preview && nextPage);
    QVERIFY(preview->mapToGlobal(QPoint(preview->width(), 0)).x()
            <= nextPage->mapToGlobal(QPoint()).x());
    QVERIFY(!fixture.visible("chapter2Image"));
    auto *panel = fixture.widget("contents");
    auto *otherPreview = fixture.widget("chapter1Image");
    QVERIFY(panel && otherPreview);
    QCOMPARE(otherPreview->x(), preview->x());
    if (fixture.visible("chapter3Image"))
        QCOMPARE(fixture.widget("chapter3Image")->x(), preview->x());
    const auto frame = panel->grab().toImage();
    for (auto *imageButton : { preview, otherPreview }) {
        const auto edge = imageButton->mapTo(panel, QPoint(0, imageButton->height() / 2));
        QCOMPARE(frame.pixelColor(edge + QPoint(1, 0)), frame.pixelColor(edge - QPoint(1, 0)));
    }
    auto *listSwitch = fixture.widget("contentsMore");
    const auto *close = fixture.widget("contentsClose");
    QCOMPARE(listSwitch->geometry().right() + 1, close->x());
    QCOMPARE(listSwitch->size(), close->size());
    QVERIFY(listSwitch->property("text").toString().isEmpty());
    QCOMPARE(fixture.widget("contentsMore")->accessibleName(),
             strings::get("chapter_contents.more"));
    if (!variant.isEmpty()) {
        capturePages(fixture, variant + "-illustrated-chapters", "contents");
        while (!fixture.visible("chapter0Image")) {
            QVERIFY(fixture.press("contentsPrevious"));
        }
    }
    const auto position = fixture.state().value("position");
    for (int i = 0; i < 2; ++i) {
        QVERIFY(fixture.press(i ? "chapter1Image" : "chapter0Image"));
        QTRY_VERIFY(fixture.widget("imageCanvas")->property("imageReady").toBool());
        QCOMPARE(fixture.widget("imageCanvas")->property("imageSize").toSize(), QSize(128, 64));
        if (!i && !variant.isEmpty())
            QVERIFY(capture(fixture, variant + "-chapter-image-preview"));
        QVERIFY(fixture.press("imageClose"));
        QVERIFY(fixture.visible("chapter0Image"));
        QCOMPARE(fixture.state().value("position"), position);
    }
    QVERIFY(fixture.press("contentsMore"));
    QVERIFY(fixture.visible("contentsShowPrinted"));
    if (!variant.isEmpty())
        QVERIFY(capture(fixture, variant + "-chapter-navigation-menu"));
    auto *menu = fixture.widget("contentsMenu");
    auto *card = menu->findChild<QWidget *>("modalCard");
    QVERIFY(card);
    QVERIFY((card->geometry().center() - menu->rect().center()).manhattanLength() <= 2);
    QVERIFY(fixture.press("contentsShowPrinted"));
    QTRY_VERIFY(fixture.visible("printedPageNumber"));
    if (!variant.isEmpty())
        QVERIFY(capture(fixture, variant + "-printed-page-input"));
    QVERIFY(fixture.press("printedPageCancel"));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.press("contentsMore"));
    QTRY_VERIFY(fixture.visible("contentsShowLandmarks"));
    QVERIFY(fixture.press("contentsShowLandmarks"));
    QTRY_COMPARE(labelText(fixture, "landmark1Title"), QString("Bibliography"));
    if (!variant.isEmpty())
        QVERIFY(capture(fixture, variant + "-publisher-landmarks"));
    QVERIFY(fixture.press("contentsMore"));
    QVERIFY(fixture.press("contentsShowChapters"));
    QTRY_VERIFY(fixture.visible("chapter0Image"));
    QVERIFY(fixture.press("contentsMore"));
    QTRY_VERIFY(fixture.visible("contentsShowLandmarks"));
    QVERIFY(fixture.press("contentsShowLandmarks"));
    QVERIFY(fixture.press("landmark1"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("References"));
}

void chapterGroups(Fixture &fixture, const QString &name)
{
    const auto previousBook = captureBook;
    captureBook = { { "title", "Nested chapter fixture" },
                    { "fixture", "Synthetic EPUB with two chapter groups" } };
    const auto restoreBook = qScopeGuard([previousBook] { captureBook = previousBook; });
    const auto revealChapter = [&](const char *chapter) {
        for (int page = 0; page < 5 && !fixture.visible(chapter); ++page)
            if (!fixture.press("contentsNext"))
                return false;
        return fixture.visible(chapter);
    };
    QVERIFY(createBook(fixture.directory.path(), "nested-chapters.epub"));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("nested-chapters.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QCOMPARE(fixture.state().value("chapters").toInt(), 5);
    QVERIFY(fixture.visible("chapter1"));
    QVERIFY(!fixture.visible("chapter4"));
    QVERIFY(fixture.press("contentsMore"));
    QVERIFY(fixture.visible("contentsShowPrinted"));
    QVERIFY(!fixture.widget("contentsShowPrinted")->isEnabled());
    QCOMPARE(fixture.widget("contentsShowPrinted")->accessibleDescription(),
             strings::get("chapter_contents.no_printed_pages"));
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-printed-page-unavailable"));
    QTest::keyClick(fixture.widget("contentsMenu"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("contentsMenu"));
    const auto initialPage = fixture.state().value("page");
    const auto graph = fixture.state().value("word_counts").toObject().value("positions");
    if (!name.isEmpty()) {
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        QVERIFY(!fixture.visible("graphWordScope"));
        QVERIFY(capture(fixture, name + "-stats-unmarked-volume"));
        QVERIFY(fixture.press("navigationChapters"));
        QTRY_VERIFY(fixture.visible("contents"));
        QVERIFY(capture(fixture, name + "-chapters-groups"));
        const auto openBoundaryMenu = [&] {
            auto *row = fixture.widget("chapter1");
            QTest::mousePress(row, Qt::LeftButton);
            QTRY_VERIFY(fixture.visible("chapterActions"));
            QTest::mouseRelease(row, Qt::LeftButton);
        };
        for (const auto *action : { "markStart", "markEnd" }) {
            openBoundaryMenu();
            QVERIFY(fixture.press(action));
            QTRY_VERIFY(!fixture.visible("chapterActions")
                        && !fixture.state().value("busy").toBool());
        }
        openBoundaryMenu();
        QVERIFY(fixture.visible("resetStart") && fixture.visible("resetEnd"));
        QVERIFY(capture(fixture, name + "-chapters-boundaries"));
        QVERIFY(fixture.press("resetEnd"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    QVERIFY(fixture.press("chapter0Toggle"));
    QVERIFY(!fixture.visible("chapter1") && !fixture.visible("chapter2"));
    QCOMPARE(fixture.state().value("page"), initialPage);
    QCOMPARE(fixture.state().value("chapters").toInt(), 5);
    QCOMPARE(fixture.state().value("word_counts").toObject().value("positions"), graph);
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-chapters-groups-collapsed"));
    QVERIFY(fixture.press("chapter3Toggle"));
    QVERIFY(fixture.visible("chapter4"));
    QVERIFY(fixture.press("chapter4"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("contents"));
    QVERIFY(fixture.state().value("page").toInt() > initialPage.toInt());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter4"));
    QVERIFY(!fixture.visible("chapter1"));
    QVERIFY(fixture.widget("chapter3Toggle")->property("checked").toBool());
    QVERIFY(fixture.press("chapter0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page"), initialPage);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    auto *groups = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsChapterGroups"));
    QVERIFY(groups);
    QCOMPARE(groups->caption(), strings::get("settings.chapter_groups_current").toUpper());
    QVERIFY(fixture.widget("settingsTapZones")->y()
            < fixture.widget("settingsControlsMenuHeading")->y());
    QVERIFY(fixture.widget("settingsControlsMenuHeading")->y()
            < fixture.widget("settingsDefaultMenuView")->y());
    QVERIFY(fixture.widget("settingsDefaultMenuView")->y()
            < fixture.widget("settingsControlsLinksHeading")->y());
    QVERIFY(fixture.widget("settingsAnnotationInteraction")->y()
            < fixture.widget("settingsControlsChapterListHeading")->y());
    QVERIFY(fixture.widget("settingsControlsChapterListHeading")->y() < groups->y());
    QVERIFY(fixture.widget("settingsControlsLinksHeading")->y()
            < fixture.widget("settingsTappableLinks")->y());
    QVERIFY(!fixture.widget("showLinkIndicator"));
    QVERIFY(!fixture.widget("linkIndicator"));
    if (!name.isEmpty())
        capturePages(fixture, name + "-settings-chapter-navigation", "settingsOptions");
    QVERIFY(fixture.reveal(groups));
    QVERIFY(fixture.press("settingsChapterGroups"));
    QTRY_VERIFY(fixture.visible("settingsChapterGroupsPopup"));
    QVERIFY(fixture.widget("settingsChapterGroups_current")->property("checked").toBool());
    QVERIFY(fixture.widget("settingsChapterGroups_current")->y()
            < fixture.widget("settingsChapterGroups_all")->y());
    QVERIFY(fixture.widget("settingsChapterGroups_all")->y()
            < fixture.widget("settingsChapterGroups_off")->y());
    const auto *preferenceTitle = fixture.widget("settingsChapterGroupsTitle");
    const auto *preferenceHint = fixture.widget("settingsChapterGroupsHint");
    QVERIFY(preferenceHint->y() > preferenceTitle->geometry().bottom() + ui::px(8));
    QCOMPARE(preferenceHint->font().pixelSize(), int(ui::metrics::notice::descriptionText));
    QVERIFY(preferenceHint->font().pixelSize() < preferenceTitle->font().pixelSize());
    if (!name.isEmpty())
        QVERIFY(capture(fixture, name + "-chapter-groups-preference"));
    QVERIFY(fixture.press("settingsChapterGroups_all"));
    QTRY_VERIFY(!fixture.visible("settingsChapterGroupsPopup"));
    QCOMPARE(groups->caption(), strings::get("settings.chapter_groups_all").toUpper());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("chapter_groups").toString(),
                 QString("all"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(revealChapter("chapter4"));
    QVERIFY(revealChapter("chapter1"));
    QVERIFY(fixture.press("contentsClose"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(fixture.directory.filePath("nested-chapters.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(revealChapter("chapter4"));
    QVERIFY(revealChapter("chapter1"));
    QVERIFY(fixture.press("contentsClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.press("settingsChapterGroups"));
    QTRY_VERIFY(fixture.visible("settingsChapterGroupsPopup"));
    QVERIFY(fixture.press("settingsChapterGroups_current"));
    QTRY_VERIFY(!fixture.visible("settingsChapterGroupsPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(!fixture.visible("chapter4"));
    QVERIFY(fixture.press("contentsClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.press("settingsChapterGroups"));
    QTRY_VERIFY(fixture.visible("settingsChapterGroupsPopup"));
    QVERIFY(fixture.press("settingsChapterGroups_off"));
    QTRY_VERIFY(!fixture.visible("settingsChapterGroupsPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("chapter_groups").toString(),
                 QString("off"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(revealChapter("chapter4"));
    QVERIFY(revealChapter("chapter0"));
    QVERIFY(!fixture.visible("chapter0Toggle"));
    QVERIFY(!fixture.visible("chapter3Toggle"));
    QCOMPARE(fixture.widget("chapter0")->x(), 0);
    if (!name.isEmpty())
        capturePages(fixture, name + "-chapters-no-collapse", "contents");
    QVERIFY(fixture.press("contentsClose"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(fixture.directory.filePath("nested-chapters.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(!fixture.visible("chapter0Toggle"));
    QVERIFY(revealChapter("chapter4"));
}

void findFootnoteReference(Fixture &fixture, const QString &path, const char *phrase,
                           const char *label)
{
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    query->setText(QString::fromLatin1(phrase));
    QVERIFY(fixture.press("searchSubmit"));
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // Clear the temporary search highlight before capturing the passage.
    const int page = fixture.state().value("page").toInt();
    QVERIFY(fixture.turnPage(1));
    QTRY_COMPARE(fixture.state().value("page").toInt(), page + 1);
    // The note's backlink can have the same label as the reference in the text.
    const auto hasReference = [&] {
        return fixture.linkPoint(path, label, LinkKind::Footnote).x() >= 0;
    };
    // Pagination can move the citation onto the page after the search phrase.
    if (hasReference())
        return;
    QVERIFY(fixture.turnPage(-1));
    QTRY_COMPARE(fixture.state().value("page").toInt(), page);
    if (hasReference())
        return;
    QVERIFY(fixture.turnPage(-1));
    QTRY_COMPARE(fixture.state().value("page").toInt(), page - 1);
    QVERIFY2(hasReference(), phrase);
}

void inpageFootnotesTour(Fixture &fixture, const QString &name, bool screenshots)
{
    const auto scene = [&](const QString &suffix) {
        return !screenshots || capture(fixture, name + "-footnotes-bottom-" + suffix);
    };
    auto files = test::linkBook();
    const QByteArray prose =
            "<p>The path followed the river through the quiet valley. Beyond the trees, the village waited in the morning light.</p>";
    files["OEBPS/first.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><body>"
            "<p id='opening'>A note can stay beside the passage that refers to it.<sup><a epub:type='noteref' href='Notes/foot%20notes.xhtml#short'>1</a></sup></p>"
            + prose.repeated(12)
            + "<p>A longer explanation continues across pages.<sup><a epub:type='noteref' href='Notes/foot%20notes.xhtml#long'>2</a></sup></p>"
            + prose.repeated(8) + "</body></html>";
    const auto path = fixture.directory.path() + "/page-notes.epub";
    QVERIFY(writeBook(fixture.directory.path(), "page-notes.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto origin = fixture.state().value("position");
    const auto original = static_cast<ReadingPage *>(fixture.widget("readingPage"))->image;
    QVERIFY(scene("off"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    if (screenshots)
        capturePages(fixture, name + "-footnotes-bottom-settings", "settingsOptions");
    QVERIFY(revealSettingsOption(fixture, "settingsInpageFootnotes"));
    auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsInpageFootnotes"));
    QVERIFY(option && !option->isChecked());
    QCOMPARE(option->font(), fixture.widget("settingsHideNonlinearFragments")->font());
    QVERIFY(fixture.press("settingsInpageFootnotes"));
    QVERIFY(!storage::readJson(fixture.paths.preferences()).value("inpage_footnotes").toBool());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.state().value("inpage_footnotes").toBool());
    QCOMPARE(fixture.state().value("position"), origin);
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("inpage_footnotes").toBool());
    QVERIFY(static_cast<ReadingPage *>(fixture.widget("readingPage"))->image != original);
    QVERIFY(scene("on"));
    auto *paper = fixture.widget("readingPage");
    const auto point = fixture.linkPoint(path, "1");
    QVERIFY(point.x() >= 0);
    QVERIFY(fixture.click(paper, point));
    QTRY_VERIFY(fixture.visible("linkPanel"));
    QVERIFY(scene("popup"));
    QVERIFY(fixture.press("linkClose"));
    QTRY_VERIFY(!fixture.visible("linkPanel"));
    bool found = false;
    for (int turn = 0; turn < 20; ++turn) {
        if (fixture.linkPoint(path, "2").x() >= 0) {
            found = true;
            break;
        }
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    QVERIFY(found);
    QVERIFY(scene("overflow"));
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(scene("continuation"));
    // A continuation bookmark must survive closing and keep its own citation.
    const auto continuation = fixture.state();
    const auto position = continuation.value("position");
    if (!screenshots) {
        QVERIFY(!continuation.value("note_reference").toString().isEmpty());
        auto *page = static_cast<ReadingPage *>(paper);
        QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
        QTRY_VERIFY(page->bookmarked);
        QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    }
    // Reopening the publication keeps the global choice and reading anchor.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    opened.clear();
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.state().value("inpage_footnotes").toBool());
    QCOMPARE(fixture.state().value("position"), position);
    if (!screenshots) {
        QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(!fixture.state().value("bookmarked").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        QVERIFY(fixture.press("bookmark0"));
        QTRY_VERIFY(!fixture.visible("bookmarkList") && !fixture.state().value("busy").toBool());
        const auto landed = fixture.state();
        QCOMPARE(landed.value("page"), continuation.value("page"));
        QCOMPARE(landed.value("chapter_title"), continuation.value("chapter_title"));
        QCOMPARE(landed.value("position"), position);
        QCOMPARE(landed.value("note_reference"), continuation.value("note_reference"));
        QVERIFY(landed.value("bookmarked").toBool());
    }
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsStyling"));
    QVERIFY(revealSettingsOption(fixture, "settingsInpageFootnotes"));
    option = qobject_cast<QCheckBox *>(fixture.widget("settingsInpageFootnotes"));
    QVERIFY(option && option->isChecked());
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QVERIFY(!option->isChecked());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(!fixture.state().value("inpage_footnotes").toBool());
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences()).value("inpage_footnotes").toBool());
}
} // namespace desktop_tests
