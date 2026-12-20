#include "ui/dialogs/modal_overlay.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks both strip-size sliders through the canvas: steps, Off, preset changes, the sheet layout and persistence after reopening.
void DesktopTests::percentageFormat_data()
{
    screenshotVariants();
}

void DesktopTests::percentageFormat()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPercentageFormat(preset, dark, false);
}

// A book that nests its chapters under one part, with only front and
// back matter beside it at the top, gets ticks for those chapters.
void DesktopTests::headerFooterTicksNested()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QByteArray body, navigation;
    for (int i = 1; i <= 6; ++i) {
        const auto number = QByteArray::number(i);
        body += "<h2 id='c" + number + "'>Chapter " + number + "</h2>"
                + QByteArray("<p>The river ran past the mill and on to the sea.</p>").repeated(40);
        navigation += "<li><a href='text.xhtml#c" + number + "'>Chapter " + number + "</a></li>";
    }
    const QMap<QString, QByteArray> files{
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' version='3.0' unique-identifier='id'><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'><dc:identifier id='id'>nested</dc:identifier><dc:title>Nested</dc:title><dc:language>en</dc:language></metadata><manifest><item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'/><item id='title' href='title.xhtml' media-type='application/xhtml+xml'/><item id='text' href='text.xhtml' media-type='application/xhtml+xml'/><item id='end' href='end.xhtml' media-type='application/xhtml+xml'/></manifest><spine><itemref idref='title'/><itemref idref='text'/><itemref idref='end'/></spine></package>" },
        { "title.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>Title</title></head><body><h1>Nested</h1></body></html>" },
        { "text.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>Text</title></head><body>" + body
                  + "</body></html>" },
        { "end.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>End</title></head><body><p>Colophon.</p></body></html>" },
        { "nav.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><head><title>Contents</title></head><body><nav epub:type='toc'><ol><li><a href='title.xhtml'>Title</a></li><li><a href='text.xhtml#c1'>The Story</a><ol>"
                  + navigation
                  + "</ol></li><li><a href='end.xhtml'>Colophon</a></li></ol></nav></body></html>" }
    };
    QVERIFY(test::writeBook(fixture.directory.path(), "nested.epub", files));
    auto layout = presetLayout(Preset::Default);
    layout.progressBar = layout.progressTicks = true;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[customKey] = toJson(layout);
    preferences[presetKey] = presetValue(Preset::Custom);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("nested.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    // Without landmarks the main text starts at the title page, so each
    // of the six chapters has a tick; the part above them would give one.
    QTRY_COMPARE_WITH_TIMEOUT(page->shownTicks().size(), 6, 20000);
    for (int i = 1; i < 6; ++i)
        QVERIFY(page->shownTicks()[i] > page->shownTicks()[i - 1]);
}

// Ticks follow the main text chosen in Chapters: only chapters that
// start inside it, on the same scale as the fill.
void DesktopTests::headerFooterTicksMainText()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QByteArray body, navigation;
    for (int i = 1; i <= 8; ++i) {
        const auto number = QByteArray::number(i);
        body += "<h2 id='c" + number + "'>Chapter " + number + "</h2>"
                + QByteArray("<p>The river ran past the mill and on to the sea.</p>").repeated(40);
        navigation += "<li><a href='text.xhtml#c" + number + "'>Chapter " + number + "</a></li>";
    }
    const QMap<QString, QByteArray> files{
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' version='3.0' unique-identifier='id'><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'><dc:identifier id='id'>marked</dc:identifier><dc:title>Marked</dc:title><dc:language>en</dc:language></metadata><manifest><item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'/><item id='text' href='text.xhtml' media-type='application/xhtml+xml'/></manifest><spine><itemref idref='text'/></spine></package>" },
        { "text.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>Text</title></head><body>" + body
                  + "</body></html>" },
        { "nav.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><head><title>Contents</title></head><body><nav epub:type='toc'><ol>"
                  + navigation + "</ol></nav></body></html>" }
    };
    QVERIFY(test::writeBook(fixture.directory.path(), "marked.epub", files));
    const auto path = fixture.directory.filePath("marked.epub");
    auto layout = presetLayout(Preset::Default);
    layout.progressBar = layout.progressTicks = true;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[customKey] = toJson(layout);
    preferences[presetKey] = presetValue(Preset::Custom);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    // The whole book: every chapter after the first has a tick.
    QTRY_COMPARE_WITH_TIMEOUT(page->shownTicks().size(), 7, 20000);
    const auto whole = page->shownTicks();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    const auto mark = [&](const char *row, const char *action) {
        auto *button = fixture.widget(row);
        QVERIFY(button && button->isVisible());
        QTest::mousePress(button, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("chapterActions"));
        QTest::mouseRelease(button, Qt::LeftButton);
        QVERIFY(fixture.press(action));
        QTRY_VERIFY(!fixture.visible("chapterActions") && !fixture.state().value("busy").toBool());
    };
    // The main text runs from chapter 2 through chapter 6: chapters 3 to
    // 6 start inside it.
    mark("chapter1", "markStart");
    mark("chapter5", "markEnd");
    QTRY_COMPARE(page->shownTicks().size(), 4);
    const auto marked = page->shownTicks();
    for (int i = 0; i < marked.size(); ++i) {
        QVERIFY(marked[i] > 0 && marked[i] < 1);
        if (i > 0)
            QVERIFY(marked[i] > marked[i - 1]);
    }
    // Rescaled to the shorter main text, not the whole book's places.
    QVERIFY(marked.first() < whole[1]);
    // The book opens again with the same ticks.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QTRY_COMPARE(page->shownTicks(), marked);
}

// Hybrid draws chapter ticks once the whole book is prepared, with no
// turn, keeps them when it adopts that book, and shows the saved ticks
// at once when the book opens again.
void DesktopTests::headerFooterTicksHybrid()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(test::writeBook(fixture.directory.path(), "songs.epub", test::songbook(60)));
    const auto path = fixture.directory.filePath("songs.epub");
    auto layout = presetLayout(Preset::Default);
    layout.progressBar = layout.progressTicks = true;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[customKey] = toJson(layout);
    preferences[presetKey] = presetValue(Preset::Custom);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && page->chrome.progressTicks);
    // The visible chapter count requests the whole layout. Wait on the
    // opening page so a turn cannot adopt it before we check the ticks.
    QTRY_VERIFY_WITH_TIMEOUT(!page->shownTicks().isEmpty(), 30000);
    QVERIFY(fixture.state().contains("book_fraction"));
    const auto ticks = page->shownTicks();
    QCOMPARE(ticks.size(), 5);
    for (int turn = 0; turn < 40 && fixture.state().contains("book_fraction"); ++turn)
        QVERIFY(fixture.turnPage(turn % 2 ? -1 : 1));
    QVERIFY(!fixture.state().contains("book_fraction"));
    QCOMPARE(page->shownTicks(), ticks);
    // The whole book keeps the ticks in its record through later turns.
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.turnPage(-1));
    QCOMPARE(page->shownTicks(), ticks);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    // The Library releases the layout. The reopened chapter keeps its saved ticks.
    renderingMode::setBuildQuietMilliseconds(600000);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.state().contains("book_fraction"));
    QVERIFY(!fixture.state().value("whole_book_ready").toBool());
    QCOMPARE(page->shownTicks(), ticks);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    // Suspending between opens must preserve the same ticks.
    qApp->applicationStateChanged(Qt::ApplicationSuspended);
    qApp->applicationStateChanged(Qt::ApplicationActive);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 20000);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.state().contains("book_fraction"));
    QVERIFY(!fixture.state().value("whole_book_ready").toBool());
    QCOMPARE(page->shownTicks(), ticks);
}

// The progress bar along the top: the header strip holds it, the footer
// gives up its room, the rule runs under the top edge, and it saves.
void DesktopTests::headerFooterProgressTop()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.reveal(fixture.widget("headerFooterProgressBar_bottom")));
    QVERIFY(fixture.press("headerFooterProgressBar_bottom"));
    QTRY_VERIFY(page->progressAtBottom());
    const int top = page->topHeight(), bottom = page->bottomHeight();
    const int inset = ui::px(8);
    const auto footerPixel = [&](int distance) {
        const auto &image = page->footerImage();
        return image.pixelColor(image.width() - 2, image.height() - 1 - distance);
    };
    QTRY_COMPARE(footerPixel(inset), ui::themeColors(page).outline);
    QCOMPARE(footerPixel(inset - 1), footerPixel(0));
    QVERIFY(fixture.press("headerFooterProgressBar_top"));
    QTRY_VERIFY(page->progressAtTop());
    const int bar = ui::metrics::reading::progressHeight;
    QCOMPARE(bar, inset + ui::px(3) + ui::px(4) + ui::px(4));
    QCOMPARE(page->topHeight(), top + bar);
    QCOMPARE(page->bottomHeight(), bottom - bar);
    // The rule is ink up to the reading position and lighter after it.
    {
        const int rule = int(ui::metrics::reading::progressRuleEdge) - 1;
        QTRY_COMPARE(page->headerImage().pixelColor(page->headerImage().width() - 2, rule),
                     ui::themeColors(page).outline);
    }
    // Chapter ticks: a toggle beside the edges, off without a bar.
    auto *ticks = fixture.widget("headerFooterProgressTicks");
    QVERIFY(ticks && ticks->isEnabled());
    QVERIFY(fixture.press("headerFooterProgressTicks"));
    QTRY_VERIFY(!page->shownTicks().isEmpty());
    QVERIFY(fixture.press("headerFooterProgressBar_off"));
    QTRY_VERIFY(!ticks->isEnabled());
    QVERIFY(fixture.press("headerFooterProgressBar_top"));
    QTRY_VERIFY(ticks->isEnabled() && page->progressAtTop());
    QTRY_VERIFY(fixture.widget("headerFooterClose")->isEnabled());
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value(headerfooter::customKey)
                         .toObject()
                         .value("progress_bar_position")
                         .toString(),
                 QString("top"));
    QVERIFY(storage::readJson(fixture.paths.preferences())
                    .value(headerfooter::customKey)
                    .toObject()
                    .value("progress_bar_ticks")
                    .toBool());
    // The rule runs just inside the top edge, the fill under its read
    // part, and each chapter tick cuts a gap through both.
    page->progressFraction = 0.5;
    page->refreshStrips();
    const auto header = page->headerImage();
    QVERIFY(!header.isNull());
    const auto ink = page->palette().color(QPalette::WindowText);
    const int rule = int(ui::metrics::reading::progressRuleEdge) - 1;
    const int fill = rule + int(ui::metrics::reading::progressFillHeight);
    const int filled = qRound(header.width() * page->progressFraction);
    QCOMPARE(header.pixelColor(filled - 1, rule), ink);
    QCOMPARE(header.pixelColor(filled - 1, fill), ink);
    QCOMPARE(header.pixelColor(header.width() - 2, rule), ui::themeColors(page).outline);
    const auto paper = header.pixelColor(header.width() - 2, 1);
    QCOMPARE(header.pixelColor(header.width() - 2, inset - 1), paper);
    QCOMPARE(header.pixelColor(header.width() - 2, inset), ui::themeColors(page).outline);
    const int tickX = qRound(header.width() * page->shownTicks().last());
    QCOMPARE(header.pixelColor(tickX, rule), paper);
    QCOMPARE(header.pixelColor(tickX, fill), paper);
    QVERIFY(header.pixelColor(tickX + 4, rule) != paper);
}

void DesktopTests::headerFooterSizes_data()
{
    screenshotVariants();
}

void DesktopTests::headerFooterSizes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkHeaderFooterSizes(preset, dark);
}

void DesktopTests::menuBookProgress_data()
{
    screenshotVariants();
}

void DesktopTests::menuBookProgress()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkMenuBookProgress(preset, dark);
}

// Checks selecting the percentage-only battery field in the paged chooser and its persistence after reopening.
void DesktopTests::batteryPercentageOnly_data()
{
    bookmarks_data();
}

void DesktopTests::batteryPercentageOnly()
{
    using namespace headerfooter;
    QFETCH(bool, dark);
    int percent = 37;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.hardware.battery = [&] { return BatteryStatus{ percent, false, false }; };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("headerFooterSlot2"));
    QTRY_VERIFY(fixture.visible("headerFooterChooser"));
    const auto showBatteryChoice = [&] {
        for (int turns = 0; turns < 10; ++turns) {
            if (fixture.visible("headerFooterField_battery_percent_only"))
                return true;
            if (!fixture.press("headerFooterFieldsNext"))
                break;
        }
        return fixture.visible("headerFooterField_battery_percent_only");
    };
    QVERIFY(showBatteryChoice());
    auto *choice =
            qobject_cast<QCheckBox *>(fixture.widget("headerFooterField_battery_percent_only"));
    QVERIFY(choice);
    QCOMPARE(choice->text(), strings::get("header_footer.field.battery_percent_only"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto saveCapture = [&](const QString &name) {
        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
        if (output.isEmpty())
            return true;
        QCoreApplication::processEvents();
        auto *surface = fixture.window.readerWindow();
        for (auto *child : surface->findChildren<QWidget *>()) {
            auto *modal = dynamic_cast<ui::ModalOverlay *>(child);
            if (!modal || !modal->isVisible())
                continue;
            auto *card = modal->card();
            if (!surface->rect().contains(QRect(card->mapTo(surface, QPoint()), card->size()))) {
                qCritical() << "Modal card extends outside the captured screen:" << name
                            << modal->objectName();
                return false;
            }
        }
        QImage pixels(surface->size(), QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        surface->render(&pixels);
        return QDir().mkpath(output)
                && pixels.save(output + '/' + name + (dark ? "-dark.png" : "-light.png"));
    };
    const auto firstSample = choice->grab().toImage();
    QVERIFY(fixture.press("headerFooterFieldsClose"));
    percent = 100;
    QVERIFY(fixture.press("headerFooterSlot2"));
    QVERIFY(showBatteryChoice());
    QVERIFY(choice->grab().toImage() != firstSample);
    QVERIFY(saveCapture("battery-percentage-chooser"));
    QVERIFY(fixture.press("headerFooterField_battery_percent_only"));
    QTRY_VERIFY(!fixture.visible("headerFooterChooser"));
    QTRY_COMPARE(page->chrome.slotFields[2], Field::BatteryPercentOnly);
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value(customKey)
                         .toObject()
                         .value("top_right")
                         .toString(),
                 QString("battery_percent_only"));
    QVERIFY(saveCapture("battery-percentage-layout"));
    QVERIFY(fixture.press("headerFooterClose"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(page->slotContents[2].text, strings::percentage(percent));
    QVERIFY(!page->slotContents[2].batteryIcon);
    QVERIFY(saveCapture("battery-percentage-reading"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    percent = 64;
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QCOMPARE(page->chrome.slotFields[2], Field::BatteryPercentOnly);
    QTRY_COMPARE(page->slotContents[2].text, strings::percentage(percent));
}
