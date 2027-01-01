#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "app/reader/panels/choice_screen.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/options/described_option.h"
#include "suite.h"
#include "app/reader/annotations/note_editor.h"
#include "reading/crosspoint.h"
#include "ui/style/fonts.h"
#include "app/reader/settings/settings_panel.h"

#include "fixture.h"
#include "ui/controls/widget_traits.h"

using namespace desktop_tests;

void ScreenshotTests::settingsSearch_data()
{
    screenshotVariants();
}

// Show the entry point, typing, live results and the destination on its own page.
void ScreenshotTests::settingsSearch()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsSearch"));
    QVERIFY(capture(fixture, name + "-settings"));
    QVERIFY(fixture.press("settingsSearch"));
    QTRY_VERIFY(fixture.visible("settingsSearchQuery"));
    QVERIFY(capture(fixture, name + "-settings-search"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("settingsSearchQuery"));
    QVERIFY(query);
    query->setText("spacing");
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    QVERIFY(capture(fixture, name + "-settings-search-results"));
    query->setText("publisher page");
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.visible("settingsPublisherPageNumbers"));
    QVERIFY(capture(fixture, name + "-settings-search-match"));
}

void ScreenshotTests::publisherFontDefault_data()
{
    screenshotVariants();
}

void ScreenshotTests::publisherFontDefault()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_font_face"] = "";
    preferences[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("fontChoice0"));
    if (phonePreset(preset)) {
        auto *cell = fixture.widget("fontChoice0");
        QVERIFY(cell->width() >= ui::px(300));
        QVERIFY(!fixture.visible("fontDefaultSlot"));
    }
    QVERIFY(capture(fixture, name + "-publisher-font-default"));
    QVERIFY(fixture.press("fontClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultFont"));
    QVERIFY(fixture.press("settingsDefaultFont"));
    QTRY_VERIFY(fixture.visible("settingsFontChoice0"));
    QVERIFY(capture(fixture, name + "-default-font-choices"));
}

void ScreenshotTests::kfFontVariants_data()
{
    screenshotVariants();
}

void ScreenshotTests::kfFontVariants()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QTemporaryDir fonts;
    QVERIFY(fonts.isValid());
    const auto source = assets->file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf");
    QVERIFY(test::renamedFontFixture(source, fonts.filePath("KF_Bitter.ttf"), "NV Bitter",
                                     "KF Bitter"));
    QVERIFY(test::renamedFontFixture(source, fonts.filePath("KF_Unique.ttf"), "NV Bitter",
                                     "KF Unique"));
    QVERIFY(test::renamedFontFixture(assets->file("fonts/ebook-core/NV_Jost-Regular.ttf"),
                                     fonts.filePath("KF_Jost.ttf"), "NV Jost", "KF Jost"));
    Fixture fixture(dark, false, false, true, false, false, {}, fonts.path());
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_font_face"] = "NV Bitter";
    preferences[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    auto *picker = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
    QVERIFY(picker);
    QStringList offeredReading;
    auto *counter = qobject_cast<QLabel *>(fixture.widget("fontPagerPage"));
    QVERIFY(counter);
    QSet<QString> seen;
    for (int page = 1; page <= 20; ++page) {
        const auto label = counter->text();
        if (seen.contains(label))
            break;
        seen.insert(label);
        offeredReading.append(picker->fontSamples().keys());
        QVERIFY(!picker->fontSamples().contains("KF Bitter"));
        QVERIFY(capture(fixture,
                        name + "-fonts-kf-variants"
                                + (page == 1 ? QString() : '-' + QString::number(page))));
        QVERIFY(fixture.press("fontPagerNext"));
        QTRY_VERIFY(counter->text() != label);
    }
    QVERIFY(seen.contains(counter->text()));
    QVERIFY(offeredReading.contains("Bitter") && offeredReading.contains("KF Unique"));
    QVERIFY(!offeredReading.contains("KF Bitter") && !offeredReading.contains("KF Jost"));
    QVERIFY(fixture.press("fontClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultFont"));
    QVERIFY(fixture.press("settingsDefaultFont"));
    QTRY_VERIFY(fixture.visible("settingsFontChoices"));
    QStringList offered;
    for (auto *button : fixture.widget("settingsFontChoices")->findChildren<QAbstractButton *>())
        offered.append(kobalt::reader::fontChoiceFamily(button));
    QVERIFY(offered.contains("NV Bitter") && offered.contains("KF Unique"));
    QVERIFY(!offered.contains("KF Bitter") && !offered.contains("KF Jost"));
    QVERIFY(capture(fixture, name + "-fonts-kf-default"));
}

// Checks the sync choice's scales, jump label, chapter starts and rows with a long nested book.
void ScreenshotTests::syncChoiceView()
{
    // War and Peace in miniature: front matter, then Books whose first
    // chapter starts on the Book's own page, five pages a chapter.
    QVector<ChapterLink> links{ { "Contents", "front", 0, 0 } };
    int page = 2;
    for (int book = 1; book <= 15; ++book) {
        links.append({ QString("BOOK %1").arg(book), {}, page, 0 });
        for (int chapter = 1; chapter <= 20; ++chapter, page += 5)
            links.append({ QString("CHAPTER %1").arg(chapter), {}, page, 1 });
    }
    const int pages = page + 3;
    const auto starts = reader::syncChapterStarts(links);
    // Each Book heading shares its page with its first chapter.
    QCOMPARE(starts.size(), 1 + 15 * 20);
    QCOMPARE(starts[1].title, QString("CHAPTER 1"));
    QCOMPARE(starts[1].parent, QString("BOOK 1"));
    QVERIFY(starts[1].top && !starts[2].top);
    QCOMPARE(reader::syncChapterParent(links, "CHAPTER 8", 2 + 8 * 100 + 7 * 5), QString("BOOK 9"));
    QVERIFY(reader::syncChapterParent(links, "Contents", 0).isEmpty());

    reader::SyncJump jump;
    jump.pages = pages;
    jump.starts = starts;
    jump.nested = true;
    jump.fromChapter = "CHAPTER 8";
    jump.fromParent = "BOOK 9";
    jump.toChapter = "CHAPTER 2";
    jump.toParent = "BOOK 9";
    jump.fromPercent = 54;
    jump.toPercent = 54.4;
    jump.device = "A reader with a deliberately long device name for comparison, and then a "
                  "little more text after that";
    jump.time = "Today at 09:00";
    reader::SyncChoiceView view(nullptr);
    const auto check = [&](int here, int synced, reader::SyncChoiceView::Scale scale,
                           const QString &label) {
        jump.here = here;
        jump.synced = synced;
        jump.hereText = strings::get("kosync.page_number").arg(here + 1);
        jump.syncedText = strings::get("kosync.page_number").arg(synced + 1);
        view.setJump(jump);
        QCOMPARE(view.scale(), scale);
        QCOMPARE(view.jumpLabel(), label);
        const int height = view.heightForWidth(688);
        QVERIFY(height > 0);
        view.resize(688, height);
        // The view draws ink, not only paper.
        const auto image = view.grab().toImage();
        QVERIFY(image.width() == 688 && image.height() == height);
        bool ink = false;
        for (int y = 0; y < image.height() && !ink; y += 2)
            for (int x = 0; x < image.width() && !ink; x += 2)
                ink = qGray(image.pixel(x, y)) < 64;
        QVERIFY(ink);
    };
    const int chapter = starts[180].page;
    check(chapter - 1, chapter + 1, reader::SyncChoiceView::Scale::Pages,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_ahead").arg(2),
                       strings::get("kosync.chapters_crossed_one")));
    check(chapter + 3, chapter + 2, reader::SyncChoiceView::Scale::Pages,
          strings::get("kosync.pages_back_one"));
    // A jump onto the last page, with neighbouring page numbers.
    check(pages - 2, pages - 1, reader::SyncChoiceView::Scale::Pages,
          strings::get("kosync.pages_ahead_one"));
    check(chapter, chapter + 12, reader::SyncChoiceView::Scale::Pages,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_ahead").arg(12),
                       strings::get("kosync.chapters_crossed").arg(2)));
    check(chapter, chapter + 13, reader::SyncChoiceView::Scale::Track,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_ahead").arg(13),
                       strings::get("kosync.chapters_crossed").arg(2)));
    check(chapter, chapter - 200, reader::SyncChoiceView::Scale::Track,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_back").arg(200),
                       strings::get("kosync.chapters_crossed").arg(40)));
    // From a quarter of the book, the graph shows the whole book.
    const int quarter = (pages + 3) / 4;
    const auto crossing = [&](int distance) {
        return std::count_if(starts.cbegin(), starts.cend(), [&](const auto &start) {
            return start.page > chapter && start.page <= chapter + distance;
        });
    };
    check(chapter, chapter + quarter - 1, reader::SyncChoiceView::Scale::Track,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_ahead").arg(strings::count(quarter - 1)),
                       strings::get("kosync.chapters_crossed")
                               .arg(strings::count(crossing(quarter - 1)))));
    check(chapter, chapter + quarter, reader::SyncChoiceView::Scale::Book,
          strings::get("kosync.jump_label")
                  .arg(strings::get("kosync.pages_ahead").arg(strings::count(quarter)),
                       strings::get("kosync.chapters_crossed")
                               .arg(strings::count(crossing(quarter)))));
    // The From row reads "Same chapter" only when the graph shows a jump.
    jump.toChapter = jump.fromChapter;
    jump.here = chapter;
    jump.synced = chapter + 1;
    QVERIFY(jump.sameChapter() && jump.startsCrossed() == 0);
    // Different chapters with one title, or a book without contents, are
    // not one chapter.
    jump.synced = chapter + 6;
    QVERIFY(jump.startsCrossed() == 1 && !jump.sameChapter());
    jump.synced = chapter + 1;
    jump.fromChapter = jump.toChapter = QString();
    QVERIFY(!jump.sameChapter());
    jump.fromChapter = jump.toChapter = "CHAPTER 8";
    view.setJump(jump);
    const int withGraph = view.heightForWidth(688);
    // Without a synced page the view keeps its rows and drops the graph.
    jump.synced = -1;
    view.setJump(jump);
    QVERIFY(!jump.drawable());
    QVERIFY(view.heightForWidth(688) > 0 && view.heightForWidth(688) < withGraph);

    const QDateTime now(QDate(2026, 11, 8), QTime(18, 0));
    QCOMPARE(reader::syncTimeText(QDateTime(QDate(2026, 11, 8), QTime(9, 0)), now),
             strings::get("kosync.today_at")
                     .arg(QLocale().toString(QTime(9, 0), QLocale::ShortFormat)));
    QCOMPARE(reader::syncTimeText(QDateTime(QDate(2026, 11, 7), QTime(21, 14)), now),
             strings::get("kosync.yesterday_at")
                     .arg(QLocale().toString(QTime(21, 14), QLocale::ShortFormat)));
    const QDateTime older(QDate(2026, 11, 3), QTime(18, 40));
    QCOMPARE(reader::syncTimeText(older, now), QLocale().toString(older, QLocale::ShortFormat));
    QCOMPARE(reader::syncTimeText(QDateTime(), now), strings::get("kosync.time_unavailable"));

    // Percentages keep one decimal, because a whole percent of a long book
    // can be several pages. The decimal separator follows the locale.
    const auto originalLocale = QLocale();
    const auto restoreLocale =
            qScopeGuard([originalLocale] { QLocale::setDefault(originalLocale); });
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    QCOMPARE(reader::syncPercentText(54.44), QString("54.4%"));
    QCOMPARE(reader::syncPercentText(54.0), QString("54.0%"));
    QCOMPARE(reader::syncPercentText(0), QString("0.0%"));
    QCOMPARE(reader::syncPercentText(100), QString("100.0%"));
    QVERIFY(reader::syncPercentText(-1).isEmpty());
    // Other device locales keep the interface's English format.
    for (const auto &locale :
         { QLocale(QLocale::Dutch, QLocale::Belgium), QLocale(QLocale::French, QLocale::France),
           QLocale(QLocale::Turkish, QLocale::Turkey) }) {
        QLocale::setDefault(locale);
        QCOMPARE(reader::syncPercentText(54.44), QStringLiteral("54.4%"));
    }
}

void ScreenshotTests::kosyncChoice_data()
{
    screenshotVariants();
}

// The real async progress choice shows its jump graph and rows after its loading message.
void ScreenshotTests::kosyncChoice()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    auto body = std::make_shared<QByteArray>("{}");
    Fixture fixture(dark, false, false, true, false, false, [body](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [body] {
            return std::make_unique<ChoiceProgressHttp>(body);
        };
    });
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", false } }));
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto earlier = fixture.state().value("position").toString();
    const int earlierPage = fixture.state().value("page").toInt();
    for (int i = 0; i < 5; ++i)
        QVERIFY(fixture.turnPage(1));
    const auto later = fixture.state().value("position").toString();
    QVERIFY(earlier != later);
    // A jump past the page boxes shows the track.
    for (int i = 0; i < ui::metrics::syncChoice::pageJump; ++i)
        QVERIFY(fixture.turnPage(1));
    const auto farther = fixture.state().value("position").toString();
    for (int i = 0; i < 5 + ui::metrics::syncChoice::pageJump; ++i)
        QVERIFY(fixture.turnPage(-1));
    QCOMPARE(fixture.state().value("page").toInt(), earlierPage);
    QVERIFY(fixture.buildKosyncPage());
    QCOMPARE(fixture.state().value("page").toInt(), earlierPage);

    struct Case
    {
        const char *scene;
        QString position;
        int direction;
        bool pages;
        QString device;
    };

    // A typical device name in one scene shows the usual row spacing. The
    // long name in the others wraps to two lines.
    const QString longName("A reader with a deliberately long device name for comparison");
    // Backward starts five pages on, so the earlier position is behind it.
    for (const auto &jump :
         { Case{ "-kosync-choice-backward", earlier, -1, true, "Kobo Clara Colour" },
           Case{ "-kosync-choice-forward", later, 1, true, longName },
           Case{ "-kosync-choice-far", farther, 1, false, longName } }) {
        if (jump.direction < 0)
            for (int i = 0; i < 5; ++i)
                QVERIFY(fixture.turnPage(1));
        else if (fixture.state().value("page").toInt() != earlierPage)
            for (int i = 0; i < 5; ++i)
                QVERIFY(fixture.turnPage(-1));
        *body = QJsonDocument(QJsonObject{ { "progress", jump.position },
                                           { "percentage", jump.direction < 0 ? 0.1 : 0.5 },
                                           { "device", jump.device },
                                           { "device_id", QString("remote") + jump.scene },
                                           { "timestamp", 1794124800 } })
                        .toJson();
        fixture.window.readerWindow()->findChild<QPushButton *>("kosyncNow")->click();
        QPointer<ui::ChoiceModal> dialog;
        QTRY_VERIFY((dialog = dynamic_cast<ui::ChoiceModal *>(fixture.widget("kosyncChoice")))
                    && dialog->isVisible() && dialog->primaryButton()->isEnabled());
        auto *view = dynamic_cast<reader::SyncChoiceView *>(
                dialog->findChild<QWidget *>("kosyncChoiceView"));
        QVERIFY(view && view->isVisible());
        QCOMPARE(view->jump().direction(), jump.direction);
        QVERIFY(view->jump().drawable());
        QCOMPARE(view->scale() == reader::SyncChoiceView::Scale::Pages, jump.pages);
        QCOMPARE(view->jump().device, jump.device);
        QVERIFY(!view->jump().fromChapter.isEmpty() && !view->jump().toChapter.isEmpty());
        auto *title = dialog->findChild<QLabel *>("modalTitle");
        QCOMPARE(title->text(),
                 strings::get(jump.direction > 0 ? "kosync.ahead_title" : "kosync.behind_title"));
        QVERIFY(!dialog->descriptionLabel()->isVisible());
        // The pages of this book count only its main text.
        const auto *note = dialog->findChild<QLabel *>("kosyncChoiceNote");
        // A phone in landscape leaves the note out when the choice needs the room.
        QVERIFY(note || screenshotDevice(preset) == "phone-landscape");
        if (note) {
            QVERIFY(note->isVisible());
            QVERIFY(note->height() >= note->heightForWidth(note->width()));
            QVERIFY(note->font().italic());
            QCOMPARE(note->alignment(), Qt::AlignCenter);
            // Its block spans the card, between the choice and the actions.
            const auto *block = note->parentWidget();
            QCOMPARE(block->parentWidget(), dialog->card());
            QVERIFY(block->width() > view->width());
            QVERIFY(block->y() >= view->mapTo(dialog->card(), QPoint(0, view->height())).y());
            QVERIFY(block->geometry().bottom() < dialog->secondaryButton()->y());
        }
        // Forward makes the jump the bold action; backward makes staying bold and focused.
        QCOMPARE(dialog->primaryButton()->text(),
                 strings::get(jump.direction > 0 ? "kosync.jump_ahead" : "kosync.go_back"));
        QCOMPARE(dialog->secondaryButton()->text(), strings::get("kosync.stay_here"));
        QCOMPARE(ui::WidgetTraits::isPrimaryAction(dialog->primaryButton()), jump.direction > 0);
        QCOMPARE(ui::WidgetTraits::isPrimaryAction(dialog->secondaryButton()), jump.direction < 0);
        if (jump.direction < 0)
            QCOMPARE(dialog->focusWidget(), dialog->secondaryButton());
        QVERIFY(capture(fixture, name + jump.scene));
        QVERIFY2(view->height() >= view->heightForWidth(view->width()),
                 qPrintable(QString("view %1, required %2")
                                    .arg(view->height())
                                    .arg(view->heightForWidth(view->width()))));
        QCOMPARE(view->visibleRegion().boundingRect(), view->rect());
        QVERIFY(dialog->card()->rect().contains(
                dialog->secondaryButton()->geometry().united(dialog->primaryButton()->geometry())));
        QVERIFY(view->mapTo(dialog->card(), QPoint(0, view->height())).y()
                <= dialog->secondaryButton()->mapTo(dialog->card(), QPoint()).y());
        QVERIFY(dialog->rect().contains(dialog->card()->geometry()));
        QVERIFY(title->height() >= title->heightForWidth(title->width()));
        dialog->secondaryButton()->click();
        QTRY_VERIFY(!dialog);
        // ChoiceProgressHttp rejects writes. Wait for the upload failure before
        // turning the page for the next scene.
        auto *status = fixture.window.readerWindow()->findChild<QLabel *>("kosyncStatus");
        QVERIFY(status);
        QTRY_COMPARE(status->text(), strings::get("kosync.server_error"));
    }
}

void ScreenshotTests::connectionsSheet_data()
{
    screenshotVariants();
}

// The Connections sheet with the desktop's simulated radios.
void ScreenshotTests::connectionsSheet()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    std::function<void(SimulatedRadios)> simulate;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        simulate = services.diagnostics.simulateRadios;
        simulate(SimulatedRadios::Kobo4);
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    // The window makes the reader's services when the book opens.
    QVERIFY(simulate);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsConnections"));
    QVERIFY(capture(fixture, name + "-settings-connections-cell"));
    QVERIFY(fixture.press("settingsConnections"));
    QTRY_VERIFY(fixture.visible("connectionsSheet"));
    QVERIFY(fixture.visible("connectionsBluetooth"));
    QVERIFY(capture(fixture, name + "-settings-connections-kobo4"));
    // Wi-Fi is on, so only Bluetooth goes busy; the capture shows it mid-change.
    QVERIFY(fixture.press("connectionsBluetooth"));
    auto *bluetooth = dynamic_cast<ui::DescribedOption *>(fixture.widget("connectionsBluetooth"));
    QVERIFY(bluetooth && bluetooth->busy());
    QVERIFY(capture(fixture, name + "-settings-connections-kobo4-busy"));
    QVERIFY(fixture.press("connectionsClose"));
    QTRY_VERIFY(!fixture.visible("connectionsSheet"));
    simulate(SimulatedRadios::Kobo6);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsConnections"));
    QVERIFY(fixture.press("settingsConnections"));
    QTRY_VERIFY(fixture.visible("connectionsSheet"));
    QVERIFY(capture(fixture, name + "-settings-connections-kobo6"));
    // Settings can hide under the sheet, for example when the device
    // sleeps. The sheet closes with it.
    fixture.widget("settingsPanel")->hide();
    QTRY_VERIFY(!fixture.visible("connectionsSheet"));
}

void ScreenshotTests::kosyncManual_data()
{
    screenshotVariants();
}

void ScreenshotTests::kosyncManual()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://sync.example" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "gallery-device" },
                                 { "automatic", false } }));
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuKosyncManual"));
    const auto *sync = fixture.widget("readingMenuKosyncManual");
    const auto *search = fixture.widget("readingMenuSearchOpen");
    QVERIFY(!sync->geometry().intersects(search->geometry()));
    QVERIFY(capture(fixture, name + "-kosync-manual-toolbar"));
    {
        NoteEditor editor(fixture.window.readerWindow(), {},
                          strings::get("annotations.edit_note_title"),
                          { "A note on the opening chapter", "Prologue", "underline", "blue",
                            ui::interfaceFont(ui::px(32)) },
                          QStringLiteral("An observation about the first chapter. ").repeated(110),
                          crosspoint::policy);
        QTRY_VERIFY(fixture.visible("noteError"));
        QVERIFY(capture(fixture, name + "-crosspoint-long-note"));
        QVERIFY(fixture.press("noteCancel"));
    }
    QVERIFY(fixture.press("readingMenuKosyncManual"));
    QTRY_VERIFY(fixture.visible("kosyncManualPrompt"));
    QVERIFY(capture(fixture, name + "-kosync-manual-prompt"));
    QVERIFY(fixture.press("kosyncManualCancel"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsKosync"));
    QVERIFY(capture(fixture, name + "-kosync-manual-settings"));
    auto *syncPage = dynamic_cast<reader::KosyncPage *>(fixture.widget("kosyncPage"));
    QVERIFY(syncPage);
    syncPage->setStatus(strings::get("kosync.auth_error"), false);
    auto *settings = static_cast<reader::SettingsPanel *>(fixture.widget("settingsPanel"));
    settings->fitContent(settings->size());
    QCoreApplication::processEvents();
    auto *status = syncPage->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QVERIFY(status->height() >= status->heightForWidth(status->width()));
    capturePages(fixture, name + "-kosync-failure", "settingsOptions");
    syncPage->setServerSystem(strings::get("crosspoint.system"));
    syncPage->setReviewCount(2);
    syncPage->setStatus(
            strings::get("crosspoint.partial").arg(strings::get("crosspoint.conflict").arg(2)),
            false);
    settings->fitContent(settings->size());
    QCoreApplication::processEvents();
    QVERIFY(status->height() >= status->heightForWidth(status->width()));
    while (auto *previous =
                   qobject_cast<QPushButton *>(fixture.widget("settingsOptionsPrevious"))) {
        if (!previous->isVisible() || !previous->isEnabled())
            break;
        QVERIFY(fixture.click(previous));
    }
    QVERIFY(capture(fixture, name + "-crosspoint-conflict"));
    crosspoint::Review note;
    note.key = "h1";
    note.local = "Check this passage against the first edition.";
    note.remote = "Compare this with the author's note in chapter three.";
    note.excerpt = "The art of printing, in its earliest days";
    crosspoint::Review bookmark;
    bookmark.key = "b1";
    bookmark.excerpt = "Chapter III. The early printers";
    int selected = -1;
    auto *menu = reader::KosyncPage::reviewMenu(
            settings->parentWidget(), { note, bookmark },
            [&](const crosspoint::Review &item) { selected = item.key == bookmark.key ? 1 : 0; });
    menu->show();
    menu->raise();
    QVERIFY(capture(fixture, name + "-crosspoint-changes"));
    auto *second = menu->findChild<QPushButton *>("crosspointChange1");
    QVERIFY(second);
    second->click();
    QCOMPARE(selected, 1);
    delete menu;
    QVector<crosspoint::Review> many;
    for (int i = 0; i < 24; ++i) {
        note.key = QStringLiteral("h%1").arg(i);
        many.append(note);
    }
    QString selectedKey;
    menu = reader::KosyncPage::reviewMenu(
            settings->parentWidget(), many,
            [&](const crosspoint::Review &item) { selectedKey = item.key; });
    menu->show();
    menu->raise();
    QCoreApplication::processEvents();
    auto *last = menu->findChild<QPushButton *>("crosspointChange23");
    auto *next = menu->findChildren<QPushButton *>(QRegularExpression("Next$")).value(0);
    QVERIFY(last && !last->isVisible());
    QVERIFY(next && next->isVisible());
    for (int i = 0; i < many.size() && next->isEnabled(); ++i)
        next->click();
    QVERIFY(last->isVisible());
    last->click();
    QCOMPARE(selectedKey, many.last().key);
    delete menu;
    auto *review = reader::KosyncPage::reviewDialog(settings->parentWidget(), note).overlay;
    review->show();
    review->raise();
    QVERIFY(capture(fixture, name + "-crosspoint-review"));
    delete review;

    // The full copies are independently paged. Reading either one must leave both choices intact.
    note.local.clear();
    note.remote.clear();
    for (int i = 1; i <= 16; ++i) {
        note.local += QStringLiteral("Sheet %1. The letters near the gutter are darker than the "
                                     "ones at the edge. Compare the broken tail of the lowercase "
                                     "g with the proof in the archive. Was this impression made "
                                     "before the type was replaced?\n\n")
                              .arg(i);
        note.remote += QStringLiteral("Sheet %1. The second edition uses a different typeface. "
                                      "Check the date on the title page and the watermark before "
                                      "attributing the change to a new printer. The library copy "
                                      "has a handwritten correction in the margin.\n\n")
                               .arg(i);
    }
    note.local = note.local.trimmed();
    note.remote = note.remote.trimmed();
    QVERIFY(crosspoint::policy.acceptsPassage(note.local));
    QVERIFY(crosspoint::policy.acceptsPassage(note.remote));
    const auto comparison = reader::KosyncPage::reviewDialog(settings->parentWidget(), note);
    review = comparison.overlay;
    review->show();
    review->raise();
    auto *compare = review->findChild<QPushButton *>("crosspointCompare");
    QVERIFY(compare && compare->isVisible());
    QVERIFY(comparison.local->isVisible() && comparison.server->isVisible());
    QVERIFY(capture(fixture, name + "-crosspoint-preview"));
    compare->click();
    QCoreApplication::processEvents();
    auto *forward = review->findChild<QPushButton *>("crosspointReaderNext");
    auto *previous = review->findChild<QPushButton *>("crosspointReaderPrevious");
    auto *localTab = review->findChild<QPushButton *>("crosspointLocalTab");
    auto *serverTab = review->findChild<QPushButton *>("crosspointServerTab");
    auto *closeReader = review->findChild<QPushButton *>("crosspointReaderClose");
    QVERIFY(forward && forward->isVisible() && forward->isEnabled());
    QVERIFY(previous && !previous->isEnabled());
    QVERIFY(localTab && localTab->isChecked() && serverTab && !serverTab->isChecked());
    QVERIFY(closeReader && closeReader->isVisible());
    QVERIFY(!comparison.local->isVisible() && !comparison.server->isVisible());
    QVERIFY(capture(fixture, name + "-crosspoint-reader"));
    forward->click();
    QVERIFY(previous->isEnabled());
    serverTab->click();
    QVERIFY(!previous->isEnabled());
    QVERIFY(capture(fixture, name + "-crosspoint-reader-2"));
    for (int page = 0; page < 256 && forward->isEnabled(); ++page)
        forward->click();
    QVERIFY(!forward->isEnabled());
    localTab->click();
    QVERIFY(previous->isEnabled());
    closeReader->click();
    QVERIFY(comparison.local->isVisible() && comparison.server->isVisible());
    compare->click();
    QVERIFY(localTab->isChecked() && previous->isEnabled());
    serverTab->click();
    QVERIFY(serverTab->isChecked() && !forward->isEnabled());
    closeReader->click();
    QVERIFY(comparison.local->isVisible() && comparison.server->isVisible());
    delete review;
    syncPage->setReviewCount(0);
    syncPage->setServerSystem(strings::get("kosync.system_compatible"));
    syncPage->setStatus(strings::get("kosync.no_connection"), false);
    settings->fitContent(settings->size());
    // Capture the same settings page with the explicit offline explanation.
    while (auto *previous =
                   qobject_cast<QPushButton *>(fixture.widget("settingsOptionsPrevious"))) {
        if (!previous->isVisible() || !previous->isEnabled())
            break;
        QVERIFY(fixture.click(previous));
    }
    capturePages(fixture, name + "-kosync-no-connection", "settingsOptions");
    syncPage->setStatus(strings::get("kosync.signed_in"), false);
    settings->fitContent(settings->size());
    // A short screen pages the sheet and the list. Show the page that
    // holds a control before pressing it.
    const auto reveal = [&](const char *prefix, const char *control) {
        const auto previous = QString(prefix) + "Previous", next = QString(prefix) + "Next";
        for (int turn = 0; turn < 10 && !fixture.visible(control); ++turn) {
            auto *back = fixture.widget(qPrintable(previous));
            if (!back || !back->isVisible() || !back->isEnabled())
                break;
            fixture.click(back);
        }
        for (int turn = 0; turn < 10 && !fixture.visible(control); ++turn) {
            auto *forward = fixture.widget(qPrintable(next));
            if (!forward || !forward->isVisible() || !forward->isEnabled())
                break;
            fixture.click(forward);
        }
        return fixture.visible(control);
    };
    const auto visit = [&](const char *name) {
        QVERIFY(reveal("settingsOptions", name));
        QVERIFY(fixture.press(name));
        QCoreApplication::processEvents();
    };
    const kosync::HttpHeaders headers{ { "CF-Access-Client-Id", "example-id" },
                                       { "CF-Access-Client-Secret", "example-secret" } };
    syncPage->setAccount("https://sync.example", "reader", true, kosync::Mode::Manual,
                         strings::get("kosync.system_compatible"), false, headers);
    visit("kosyncAccount");
    capturePages(fixture, name + "-kosync-account", "settingsOptions");
    visit("kosyncHeaders");
    capturePages(fixture, name + "-kosync-headers", "settingsOptions");
    visit("kosyncHeaderValue2");
    QTRY_VERIFY(fixture.visible("kosyncInput"));
    QVERIFY(capture(fixture, name + "-kosync-header-editor"));
    QVERIFY(fixture.press("kosyncEditCancel"));
    QTRY_VERIFY(!fixture.visible("kosyncInput"));
    visit("kosyncBack");
    QVERIFY(reveal("settingsOptions", "kosyncServerType"));
    QVERIFY(fixture.press("kosyncServerType"));
    QTRY_VERIFY(fixture.visible("kosyncServerTypeDialog"));
    QVERIFY(capture(fixture, name + "-kosync-server-type"));
    QVERIFY(fixture.press("kosyncServerTypeCancel"));
    QTRY_VERIFY(!fixture.visible("kosyncServerTypeDialog"));
    visit("kosyncBack");
    visit("kosyncDeviceOptions");
    capturePages(fixture, name + "-kosync-device", "settingsOptions");
    syncPage->setServerSystem(strings::get("crosspoint.system"));
    syncPage->setAnnotations(true, false);
    settings->fitContent(settings->size());
    QVERIFY(reveal("settingsOptions", "kosyncAnnotations"));
    QVERIFY(capture(fixture, name + "-crosspoint-settings"));
    syncPage->confirmAnnotations([] { });
    QTRY_VERIFY(fixture.visible("kosyncAnnotationsDialog"));
    QVERIFY(capture(fixture, name + "-crosspoint-confirm"));
    QVERIFY(fixture.press("kosyncAnnotationsCancel"));
    QTRY_VERIFY(!fixture.visible("kosyncAnnotationsDialog"));
    visit("kosyncBack");
    visit("kosyncAccount");
    syncPage->setAnnotations(false, false);
    syncPage->setServerType(kosync::ServerType::Standard, false);
    syncPage->setServerSystem({});
    settings->fitContent(settings->size());
    QVERIFY(reveal("settingsOptions", "kosyncServerType"));
    auto *fallback = reader::KosyncPage::fallbackDialog(settings->parentWidget());
    fallback->setGeometry(settings->parentWidget()->rect());
    fallback->show();
    fallback->raise();
    QVERIFY(capture(fixture, name + "-crosspoint-fallback"));
    delete fallback;
    syncPage->setServerType(kosync::ServerType::Automatic, false);
    syncPage->setServerSystem(strings::get("kosync.system_compatible"));
    settings->fitContent(settings->size());
    QVERIFY(reveal("settingsOptions", "kosyncLogout"));
    QVERIFY(fixture.press("kosyncLogout"));
    QTRY_VERIFY(fixture.visible("kosyncLogoutDialog"));
    QVERIFY(capture(fixture, name + "-kosync-logout"));
    QVERIFY(fixture.press("kosyncLogoutCancel"));
    QTRY_VERIFY(!fixture.visible("kosyncLogoutDialog"));
    visit("kosyncBack");
    visit("kosyncDeviceOptions");
    QVERIFY(reveal("settingsOptions", "kosyncMatching"));
    QVERIFY(fixture.press("kosyncMatching"));
    QTRY_VERIFY(fixture.visible("kosyncMatchingDialog"));
    QVERIFY(capture(fixture, name + "-kosync-matching"));
    QVERIFY(fixture.press("kosyncMatchingCancel"));
    QTRY_VERIFY(!fixture.visible("kosyncMatchingDialog"));
    visit("kosyncBack");
    const auto chooseMode = [&](const char *scene, const char *choice) {
        visit("kosyncAutomatic");
        QTRY_VERIFY(fixture.visible("kosyncAutomaticPopup"));
        capturePages(fixture, name + scene, "kosyncAutomaticPopup");
        QVERIFY(reveal("kosyncAutomaticPopup", choice));
        QVERIFY(fixture.press(choice));
        QTRY_VERIFY(!fixture.visible("kosyncAutomaticPopup"));
    };
    chooseMode("-kosync-automatic-off", "kosyncManualSmartSync");
    chooseMode("-kosync-manual-smart-sync", "kosyncAutomaticOn");
    chooseMode("-kosync-automatic", "kosyncAutomaticOn");
    syncPage->setLastSync(QDateTime(QDate(2026, 1, 1), QTime(9, 12)));
    settings->fitContent(settings->size());
    QVERIFY(fixture.reveal(fixture.widget("kosyncNow")));
    capturePages(fixture, name + "-kosync-dashboard", "settingsOptions");
    syncPage->setCancellable(true);
    syncPage->setStatus(strings::get("kosync.syncing"), true);
    settings->fitContent(settings->size());
    QVERIFY(fixture.reveal(fixture.widget("kosyncNow")));
    QVERIFY(capture(fixture, name + "-kosync-dashboard-busy"));
    syncPage->setCancellable(false);
    syncPage->setStatus({}, false);
    settings->fitContent(settings->size());
    visit("kosyncScheduleRow");
    QTRY_VERIFY(fixture.visible("kosyncSchedulePopup"));
    // E-reader previews offer the Kobo moments; phone layouts do not.
    QCOMPARE(bool(fixture.widget("kosyncOnSleepWakeRow")), !phonePreset(preset));
    QCOMPARE(bool(fixture.widget("kosyncWifiRow")), !phonePreset(preset));
    capturePages(fixture, name + "-kosync-schedule", "kosyncSchedulePopup");
    QVERIFY(reveal("kosyncSchedulePopup", "kosyncInterval"));
    QVERIFY(fixture.press("kosyncInterval"));
    QTRY_VERIFY(fixture.visible("kosyncIntervalPopup"));
    // The list opens on the page with the current choice. Capture from its first page.
    QVERIFY(reveal("kosyncIntervalPopup", "kosyncInterval_0"));
    capturePages(fixture, name + "-kosync-interval", "kosyncIntervalPopup");
    QVERIFY(reveal("kosyncIntervalPopup", "kosyncInterval_5"));
    QVERIFY(fixture.press("kosyncInterval_5"));
    QTRY_VERIFY(!fixture.visible("kosyncIntervalPopup"));
    QVERIFY(fixture.press("kosyncScheduleClose"));
    QTRY_VERIFY(!fixture.visible("kosyncSchedulePopup"));
    syncPage->setSchedule({});
    syncPage->setAnnotations(true, true);
    syncPage->setSendMetadata(true);
    syncPage->setAccount("https://sync.example", "reader", true, kosync::Mode::Automatic,
                         strings::get("crosspoint.system"), true);
    settings->fitContent(settings->size());
    QVERIFY(fixture.reveal(fixture.widget("kosyncIdentity")));
    capturePages(fixture, name + "-kosync-setup", "settingsOptions");
    visit("kosyncLater");
    capturePages(fixture, name + "-kosync-later", "settingsOptions");
    syncPage->setAccount("https://sync.example", "reader", true, kosync::Mode::Automatic);
    settings->fitContent(settings->size());
    auto *notice = new reader::KosyncNotice(fixture.window.readerWindow());
    notice->show();
    notice->raise();
    notice->fitCard();
    QVERIFY(capture(fixture, name + "-kosync-syncing"));
    notice->complete();
    QVERIFY(capture(fixture, name + "-kosync-completed"));
    notice->hide();
    delete notice;
    syncPage->setAccount("https://sync.example", "reader", false, kosync::Mode::Manual);
    settings->fitContent(settings->size());
    visit("kosyncHeaders");
    capturePages(fixture, name + "-kosync-login-headers", "settingsOptions");
    visit("kosyncCloudflare");
    capturePages(fixture, name + "-kosync-cloudflare", "settingsOptions");
    visit("kosyncAddHeader");
    QTRY_VERIFY(fixture.visible("kosyncInput"));
    QVERIFY(capture(fixture, name + "-kosync-add-header"));
    QVERIFY(fixture.press("kosyncEditCancel"));
}
