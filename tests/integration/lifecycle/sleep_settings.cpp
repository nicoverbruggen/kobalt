#include "ui/controls/buttons/caption_button.h"
#include "suite.h"
#include "fixture.h"
#include "publication/publication.h"
#include "publication/whole_book_memory.h"
#include "render/sleep_paint.h"
#include <QPainter>

using namespace lifecycle;

// Chapter time keeps minute precision while the book and sleep screen share the format.
void ReaderLifecycleTests::timeRemainingFormatShared_data()
{
    QTest::addColumn<bool>("approximate");
    QTest::newRow("detailed") << false;
    QTest::newRow("approximate") << true;
}

void ReaderLifecycleTests::timeRemainingFormatShared()
{
    QFETCH(bool, approximate);
    const auto paths = testPaths();
    auto layout = headerfooter::presetLayout(headerfooter::Preset::Default);
    layout.slotFields[0] = headerfooter::Field::ChapterTimeLeft;
    layout.slotFields[5] = headerfooter::Field::BookTimeLeft;
    for (auto &uppercase : layout.uppercase)
        uppercase = false;
    QVERIFY(storage::writeJson(
            paths.preferences(),
            { { "time_remaining_format", approximate ? "approximate" : "detailed" },
              { sleep::preferenceKey, "page" },
              { headerfooter::presetKey, "custom" },
              { headerfooter::customKey, headerfooter::toJson(layout) } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = {
        QUrl::fromLocalFile(QFileInfo(coverBook()).absoluteFilePath()).toString(), "OEBPS/c1.xhtml",
        100, 1, true
    };
    host.positions = nickel::positionCodec();
    host.progress->hasEstimates = true;
    host.progress->remaining = { 18 * 60000, 83 * 60000 };
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = dynamic_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QTRY_COMPARE(page->slotContents[0].text, QString("18 min left"));
    QTRY_COMPARE(page->slotContents[5].text,
                 approximate ? QString("about 1 h 30 min left") : QString("1 h 23 min left"));
    const auto snapshot = host.window()->powerScreenSnapshot();
    QVERIFY(!snapshot.image.isNull());
    QCOMPARE(snapshot.remaining,
             approximate ? QString("about 1 h 30 min to go") : QString("83 min to go"));
}

void ReaderLifecycleTests::sleepTimeLeftApproximate()
{
    QCOMPARE(reader::sleepTimeLeft(-1, true), QString());
    QCOMPARE(reader::sleepTimeLeft(0, true), QString());
    QCOMPARE(reader::sleepTimeLeft(1, true), QString("1 min to go"));
    QCOMPARE(reader::sleepTimeLeft(12 * 60000, true), QString("12 min to go"));
    QCOMPARE(reader::sleepTimeLeft(15 * 60000, true), QString("about 15 minutes to go"));
    QCOMPARE(reader::sleepTimeLeft(23 * 60000, true), QString("about 30 minutes to go"));
    QCOMPARE(reader::sleepTimeLeft(61 * 60000, true), QString("about an hour to go"));
    QCOMPARE(reader::sleepTimeLeft(78 * 60000, true), QString("about 1 h 15 min to go"));
    QCOMPARE(reader::sleepTimeLeft(120 * 60000, true), QString("about 2 hours to go"));
}

void ReaderLifecycleTests::sleepTimeLeftUsesHoursAboveTwoHours()
{
    QCOMPARE(reader::sleepTimeLeft(-1), QString());
    QCOMPARE(reader::sleepTimeLeft(0), QString("0 min to go"));
    QCOMPARE(reader::sleepTimeLeft(1), QString("1 min to go"));
    QCOMPARE(reader::sleepTimeLeft(37 * 60000), QString("37 min to go"));
    QCOMPARE(reader::sleepTimeLeft(120 * 60000 - 1), QString("120 min to go"));
    QCOMPARE(reader::sleepTimeLeft(120 * 60000), QString("120 min to go"));
    QCOMPARE(reader::sleepTimeLeft(120 * 60000 + 1), QString("2 h 1 min to go"));
    QCOMPARE(reader::sleepTimeLeft(121 * 60000), QString("2 h 1 min to go"));
    QCOMPARE(reader::sleepTimeLeft(180 * 60000), QString("3 h 0 min to go"));
    QCOMPARE(reader::sleepTimeLeft(217 * 60000), QString("3 h 37 min to go"));
}

void ReaderLifecycleTests::sleepScreenDefaultsMigrateOnce()
{
    QCOMPARE(sleep::mode({}), sleep::Mode::Cover);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("reader-settings.json");
    for (const auto oldMode : { sleep::Mode::Stock, sleep::Mode::Cover, sleep::Mode::Page }) {
        for (const auto &oldTile : { QString("band"), QString("card"), QString("bookmark") }) {
            QVERIFY(storage::writeJson(path,
                                       { { sleep::preferenceKey, sleep::value(oldMode) },
                                         { sleep::tileKey, oldTile } }));
            const auto migrated = storage::readPreferences(path).object;
            QCOMPARE(sleep::mode(migrated),
                     oldMode == sleep::Mode::Stock ? sleep::Mode::Cover : oldMode);
            QCOMPARE(sleep::tile(migrated),
                     oldTile == "card" ? sleep::Tile::Card : sleep::Tile::Bookmark);
            QCOMPARE(storage::readJson(path), migrated);
        }
    }
    QVERIFY(storage::writePreferences(path, { { sleep::preferenceKey, "stock" } }));
    QCOMPARE(sleep::mode(storage::readPreferences(path).object), sleep::Mode::Stock);
    for (const auto mode : sleep::modes) {
        QCOMPARE(sleep::mode({ { sleep::preferenceKey, sleep::value(mode) },
                               { "kobalt_sleep_screen", true } }),
                 mode);
    }
    for (const auto &invalid :
         { QJsonValue("unknown"), QJsonValue(true), QJsonValue(QJsonValue::Null) }) {
        QCOMPARE(
                sleep::mode({ { sleep::preferenceKey, invalid }, { "kobalt_sleep_screen", true } }),
                sleep::Mode::Cover);
    }
    QCOMPARE(sleep::tile({}), sleep::Tile::Bookmark);
    for (const auto tile : sleep::tiles) {
        QCOMPARE(sleep::tile({ { sleep::tileKey, sleep::value(tile) } }), tile);
        QCOMPARE(appearance::cleanPreferences({ { sleep::tileKey, sleep::value(tile) } })
                         .value(sleep::tileKey),
                 QJsonValue(sleep::value(tile)));
    }
    for (const auto &invalid :
         { QJsonValue("unknown"), QJsonValue(true), QJsonValue(QJsonValue::Null) }) {
        QCOMPARE(sleep::tile({ { sleep::tileKey, invalid } }), sleep::Tile::Bookmark);
        QVERIFY(!appearance::cleanPreferences({ { sleep::tileKey, invalid } })
                         .contains(sleep::tileKey));
    }
}

void ReaderLifecycleTests::sleepPngOverlaysUseEitherFolder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(QDir(directory.path()).mkpath("kobalt"));
    QVERIFY(QDir(directory.path()).mkpath("nickel/wallpaper/overlay"));
    const auto kobalt = directory.filePath("kobalt");
    const auto nickel = directory.filePath("nickel");
    const QStringList folders{ kobalt, nickel };
    QImage png(6, 6, QImage::Format_ARGB32);
    png.fill(Qt::transparent);
    png.setPixel(3, 3, qRgb(255, 0, 0));
    QVERIFY(png.save(nickel + "/wallpaper/overlay/ignored.png"));
    QImage opaque(6, 6, QImage::Format_RGB32);
    opaque.fill(Qt::red);
    QVERIFY(opaque.save(kobalt + "/opaque.png"));
    QVERIFY(storage::loadSleepOverlay(folders).isNull());
    for (const auto &folder : folders) {
        const auto path = folder + "/art.png";
        QVERIFY(png.save(path));
        const auto overlay = storage::loadSleepOverlay(folders);
        QVERIFY(overlay.hasAlphaChannel());
        QImage page(6, 6, QImage::Format_RGB32);
        page.fill(Qt::white);
        sleep::drawOverlay(page, overlay);
        QCOMPARE(page.pixel(0, 0), qRgb(255, 255, 255));
        QCOMPARE(page.pixel(3, 3), qRgb(255, 0, 0));
        QVERIFY(QFile::remove(path));
    }
}

// Checks the gallery, and that it explains how to add PNGs when that design is unavailable.
void ReaderLifecycleTests::sleepNativePreviewFollowsSettings()
{
    QImage cover(600, 900, QImage::Format_RGB32);
    cover.fill(Qt::gray);
    sleep::Snapshot sample;
    sample.progress = "42% read";
    const auto preview = [&](sleep::NativePreview native) {
        reader::SleepGallery gallery(nullptr, { { sleep::Design::Stock, true } },
                                     sleep::Design::Stock, sample, QSize(1072, 1448), native);
        gallery.resize(1072, 1448);
        gallery.setCover(cover);
        gallery.show();
        QCoreApplication::processEvents();
        auto *grid = gallery.findChild<QWidget *>("sleepGalleryGrid");
        return grid->grab().toImage();
    };
    const auto plain = preview({ false, false, false });
    QCOMPARE(plain, preview({ false, true, true }));
    const auto inset = preview({ true, false, true });
    QCOMPARE(inset, preview({ true, false, false }));
    const auto full = preview({ true, true, false });
    const auto info = preview({ true, true, true });
    QVERIFY(plain != inset);
    QVERIFY(inset != full);
    QVERIFY(full != info);
    const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(plain.save(capture + "/native-preview-plain.png"));
        QVERIFY(inset.save(capture + "/native-preview-inset.png"));
        QVERIFY(full.save(capture + "/native-preview-full.png"));
        QVERIFY(info.save(capture + "/native-preview-info.png"));
    }
}

static bool closeSleepSettings(Canvas &canvas, ReaderFixture &host)
{
    auto *window = host.window();
    if (!click(canvas, window->findChild<QPushButton *>("sleepGalleryClose"))
        || !QTest::qWaitFor([&] { return !window->findChild<QWidget *>("sleepGallery"); })
        || !click(canvas, window->findChild<QPushButton *>("settingsClose")))
        return false;
    return QTest::qWaitFor([&] {
        auto *panel = window->findChild<QWidget *>("settingsPanel");
        return !panel || !panel->isVisible();
    });
}

void ReaderLifecycleTests::sleepSettingsShowWhereToAddPngs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto state = std::make_shared<test::SleepPresentationState>();
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.sleepOverlayDirectories = { directory.path() };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const QSize size(1072, 1448);
    // Review captures can open a book with a cover, so the previews show it.
    host.open(qEnvironmentVariable("KOBALT_SLEEP_CAPTURE_BOOK", textBook), size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), size);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
    auto *row = host.window()->findChild<QPushButton *>("settingsSleepScreen");
    QVERIFY(row && row->isVisible());
    const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(host.window()->grab().save(capture + "/sleep-settings.png"));
    }
    QVERIFY(click(canvas, row));
    // The row opens the gallery: four sleep screens a page, today's choice first.
    auto *gallery = host.window()->findChild<QWidget *>("sleepGallery");
    QTRY_VERIFY(gallery && gallery->isVisible());
    auto *grid = gallery->findChild<QWidget *>("sleepGalleryGrid");
    QVERIFY(grid && grid->isVisible());
    auto *follow = gallery->findChild<QPushButton *>("sleepFollowOrientation");
    QVERIFY(follow);
    QVERIFY(click(canvas, follow));
    QVERIFY(!storage::readPreferences(paths.preferences())
                     .object.contains(sleep::followOrientationKey));
    auto *notice = gallery->findChild<QWidget *>("sleepOrientationNotice");
    QTRY_VERIFY(notice && notice->isVisible());
    auto *noticeText = notice->findChild<QLabel *>("buttonFeedbackText");
    QVERIFY(noticeText);
    QCOMPARE(noticeText->text(), strings::get("sleep.rotation_disabled"));
    QVERIFY(click(canvas, follow));
    QVERIFY(!storage::readPreferences(paths.preferences())
                     .object.contains(sleep::followOrientationKey));
    QTRY_COMPARE(noticeText->text(), strings::get("sleep.rotation_enabled"));

    auto *counter = gallery->findChild<QLabel *>("sleepGalleryPage");
    QVERIFY(counter);
    const auto firstPage = counter->text();
    const auto readingPage = host.session()->state().value("page");
    host.window()->physicalPageButton(Qt::Key_F23, -1);
    QCOMPARE(counter->text(), firstPage);
    const int pages = 5;
    for (int index = 0; index < pages; ++index) {
        if (!capture.isEmpty())
            QVERIFY(host.window()->grab().save(capture
                                               + QString("/sleep-gallery-%1.png").arg(index + 1)));
        if (index + 1 < pages) {
            const auto before = counter->text();
            host.window()->physicalPageButton(Qt::Key_F24, 1);
            QVERIFY(counter->text() != before);
        }
    }
    const auto lastPage = counter->text();
    host.window()->physicalPageButton(Qt::Key_F24, 1);
    QCOMPARE(counter->text(), lastPage);
    for (int index = 1; index < pages; ++index)
        host.window()->physicalPageButton(Qt::Key_F23, -1);
    QCOMPARE(counter->text(), firstPage);
    QCOMPARE(host.session()->state().value("page"), readingPage);
    for (int index = 1; index < pages; ++index)
        host.window()->physicalPageButton(Qt::Key_F24, 1);
    // PNG over text is the only entry on the last page. Without PNGs it is
    // unavailable, and a tap explains where to add them.
    const auto cell = QPoint(grid->width() / 4, grid->height() / 4);
    QVERIFY(clickAt(canvas, grid->mapTo(canvas.surface(), cell)));
    auto *help = host.window()->findChild<QWidget *>("sleepOverlayHelpPopup");
    QTRY_VERIFY(help && help->isVisible());
    QVERIFY(gallery->isVisible());
    const auto text = strings::get("settings.sleep_overlay_description");
    QVERIFY(text.contains(".adds/kobalt/screensaver"));
    QVERIFY(text.contains(".adds/screensaver"));
    auto *hint = help->findChild<QLabel *>("sleepOverlayHelpHint");
    QVERIFY(hint && hint->isVisible());
    QCOMPARE(hint->text(), text);
    if (!capture.isEmpty())
        QVERIFY(host.window()->grab().save(capture + "/sleep-overlay-help.png"));
    // The card has no other action, so its button closes it. A tap on the
    // card's text keeps it open.
    auto *title = help->findChild<QWidget *>("sleepOverlayHelpTitle");
    QVERIFY(title);
    QVERIFY(clickAt(canvas, title->mapTo(canvas.surface(), title->rect().center())));
    QVERIFY(help->isVisible());
    auto *close = help->findChild<QPushButton *>("sleepOverlayHelpClose");
    QVERIFY(close && close->isVisible());
    QVERIFY(click(canvas, close));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepOverlayHelpPopup"));
    QVERIFY(gallery->isVisible());
    // A tap on the backdrop also closes only the help, not the gallery.
    QVERIFY(clickAt(canvas, grid->mapTo(canvas.surface(), cell)));
    QTRY_VERIFY((help = host.window()->findChild<QWidget *>("sleepOverlayHelpPopup"))
                && help->isVisible());
    QVERIFY(clickAt(canvas, help->mapTo(canvas.surface(), QPoint(help->width() / 2, 4))));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepOverlayHelpPopup"));
    QVERIFY(gallery->isVisible());
    QVERIFY(closeSleepSettings(canvas, host));
    QCOMPARE(
            storage::readPreferences(paths.preferences()).object.value(sleep::followOrientationKey),
            QJsonValue(true));
}

void ReaderLifecycleTests::openSettingsSavedBeforeLeaving_data()
{
    QTest::addColumn<bool>("asleep");
    QTest::addColumn<bool>("direct");
    QTest::newRow("sleep") << true << false;
    QTest::newRow("background") << false << false;
    QTest::newRow("checkpoint") << false << true;
}

// Sleep and the background save choices that already took effect while Settings is open.
void ReaderLifecycleTests::openSettingsSavedBeforeLeaving()
{
    QFETCH(bool, asleep);
    QFETCH(bool, direct);
    const auto paths = testPaths();
    const auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSleepScreen")));
    auto *follow = host.window()->findChild<QPushButton *>("sleepFollowOrientation");
    QTRY_VERIFY(follow && follow->isVisible());
    const bool before = follow->isChecked();
    QVERIFY(click(canvas, follow));
    QCOMPARE(follow->isChecked(), !before);
    const auto stored = [&] {
        return storage::readPreferences(paths.preferences())
                .object.value(sleep::followOrientationKey);
    };
    QVERIFY(stored() != QJsonValue(!before));
    if (asleep) {
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        QTRY_COMPARE(stored(), QJsonValue(!before));
        host.window()->wakeReader();
    } else if (direct) {
        host.window()->checkpoint();
        QTRY_COMPARE(stored(), QJsonValue(!before));
    } else {
        bool saved = false;
        host.window()->checkpointForBackground([&](bool ok) { saved = ok; });
        QTRY_VERIFY(saved);
        QCOMPARE(stored(), QJsonValue(!before));
    }
}

// Activity must recheck the book before returning a cached cover.
void ReaderLifecycleTests::activityCoverReplacement()
{
    QTemporaryDir root;
    const auto path = root.filePath("book.epub");
    QVERIFY(QFile::copy(coverBook(), path));
    library::CoverThumbnails thumbnails(root.filePath("cache"));
    QImage image;
    bool done = false, missing = false;
    const auto request = [&] {
        done = false;
        thumbnails.request({ { "fixture", path } }, QSize(32, 32),
                           [&](const QString &, const QImage &result, bool gone) {
                               image = result;
                               missing = gone;
                               done = true;
                           });
    };
    request();
    QTRY_VERIFY(done);
    QVERIFY(!image.isNull() && !missing);
    QVERIFY(QFile::remove(path));
    QVERIFY(QFile::copy(textBook, path));
    request();
    QTRY_VERIFY(done);
    QVERIFY(image.isNull() && !missing);
    QVERIFY(QFile::remove(path));
    request();
    QTRY_VERIFY(done);
    QVERIFY(image.isNull() && missing);

    // Existing document, verified once, now temporarily over the preview budget.
    const auto story = root.filePath("The crossing.md");
    const auto pages = QByteArray("The boat drifted slowly across the lake.\n\n").repeated(125000);
    QFile file(story);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(pages), pages.size());
    file.close();
    const QString key =
            "file-"
            + QString::fromLatin1(
                    kobalt::Publication::document("The crossing.md", pages).fingerprint());
    const auto check = [&](qint64 available) {
        kobalt::setMemorySampleProvider(
                [available] { return kobalt::MemorySample{ 448932, available }; });
        done = false;
        thumbnails.request({ { key, story } }, QSize(32, 32),
                           [&](const QString &, const QImage &cover, bool gone) {
                               image = cover;
                               missing = gone;
                               done = true;
                           });
        const bool returned = QTest::qWaitFor([&] { return done; }, 5000);
        kobalt::setMemorySampleProvider({});
        return returned && image.isNull() && !missing;
    };
    QVERIFY(check(178752));
    QVERIFY(QFileInfo::exists(story));
    QVERIFY2(check(114688), "A deferred preview was reported as a missing book");
}

void ReaderLifecycleTests::sleepCustomEditorShowsTheCover_data()
{
    QTest::addColumn<bool>("nativeScreen");
    QTest::newRow("with-native-screen-and-wallpapers") << true;
    QTest::newRow("without-native-screen-or-wallpapers") << false;
}

// The Custom editor shows the cover even when the chosen design does not
// draw it, also when it opens again after Done.
void ReaderLifecycleTests::sleepCustomEditorShowsTheCover()
{
    QFETCH(bool, nativeScreen);
    QTemporaryDir wallpapers;
    QVERIFY(wallpapers.isValid());
    const auto paths = testPaths();
    QJsonObject preferences{ { "sleep_defaults_migrated", true } };
    sleep::setDesign(preferences, sleep::Design::Stock);
    sleep::Custom custom;
    custom.sleep = { sleep::Mode::Cover, sleep::Design::Seal, {} };
    sleep::setCustom(preferences, custom);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    const auto state = std::make_shared<test::SleepPresentationState>();
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.showStockSleepScreen = nativeScreen;
        services.hardware.brand = nativeScreen ? ReaderBrand::Tolino : ReaderBrand::Other;
        if (nativeScreen)
            services.lifecycle.sleepWallpaperDirectories = { wallpapers.path() };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const QSize size(1072, 1448);
    host.open(coverBook(), size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), size);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
    auto *row = dynamic_cast<ui::CaptionButton *>(
            host.window()->findChild<QPushButton *>("settingsSleepScreen"));
    QVERIFY(row);
    QCOMPARE(row->caption(), nativeScreen ? QStringLiteral("STOCK") : QString());
    QVERIFY(click(canvas, row));
    auto *gallery = host.window()->findChild<QWidget *>("sleepGallery");
    QVERIFY(gallery && gallery->isVisible());
    auto *grid = gallery->findChild<QWidget *>("sleepGalleryGrid");
    QVERIFY(grid);
    // Custom follows the stock screen when the host offers one.
    const QPoint customCell(grid->width() * (nativeScreen ? 3 : 1) / 4, grid->height() / 4);
    const auto openEditor = [&]() -> QWidget * {
        if (!clickAt(canvas, grid->mapTo(canvas.surface(), customCell)))
            return nullptr;
        QWidget *editor = nullptr;
        (void)QTest::qWaitFor([&] {
            editor = host.window()->findChild<QWidget *>("sleepEditor");
            return editor && editor->isVisible();
        });
        return editor;
    };
    // The fixture cover is green on its left half; the backdrop is black.
    const auto showsCover = [](QWidget *editor) {
        auto *preview = editor->findChild<QWidget *>("sleepEditorPreview");
        if (!preview)
            return false;
        const auto image = preview->grab().toImage();
        const QColor colour(image.pixel(image.width() * 35 / 100, image.height() / 2));
        return colour.green() > 100 && colour.blue() < 80;
    };
    auto *editor = openEditor();
    QVERIFY(editor);
    auto *help = editor->findChild<QPushButton *>("sleepEditorHelp");
    QCOMPARE(help && help->isVisible(), nativeScreen);
    QTRY_VERIFY(showsCover(editor));
    // The editor covers the gallery. A hardware page button must not
    // change the hidden gallery page behind it.
    auto *counter = gallery->findChild<QLabel *>("sleepGalleryPage");
    auto *nextPage = gallery->findChild<QPushButton *>("sleepGalleryNext");
    QVERIFY(counter && nextPage && nextPage->isEnabled());
    const auto startingPage = counter->text();
    host.window()->pageButton(1);
    QCOMPARE(counter->text(), startingPage);
    QVERIFY(click(canvas, editor->findChild<QPushButton *>("sleepEditorDone")));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepEditor")
                || !host.window()->findChild<QWidget *>("sleepEditor")->isVisible());
    QVERIFY(gallery->isVisible());
    host.window()->pageButton(1);
    QVERIFY(counter->text() != startingPage);
    host.window()->pageButton(-1);
    QCOMPARE(counter->text(), startingPage);
    editor = openEditor();
    QVERIFY(editor);
    // Done kept the decoded cover, so it shows at once.
    QVERIFY(showsCover(editor));
    auto *customEditor = dynamic_cast<reader::SleepEditor *>(editor);
    QVERIFY(customEditor);
    auto *preview = customEditor->findChild<QWidget *>("sleepEditorPreview");
    auto *next = customEditor->findChild<QPushButton *>("sleepEditorBackdropNext");
    QVERIFY(preview && next);
    QSize bound;
    customEditor->wallpaperWanted = [&](const QString &, QSize requested) { bound = requested; };
    for (int i = 0; i < 3; ++i)
        next->click();
    preview->grab();
    QVERIFY(!bound.isEmpty());
    QVERIFY(bound.height() < preview->height() * preview->devicePixelRatioF());
    QVERIFY(bound.width() < preview->width() * preview->devicePixelRatioF());
    const auto oldBound = bound;
    preview->setFixedHeight(preview->height() / 2);
    preview->grab();
    QVERIFY(bound.height() < oldBound.height());
    QImage first(16, 16, QImage::Format_RGB32);
    customEditor->setWallpaper("first", oldBound, first);
    QVERIFY(first.isDetached());
    customEditor->setWallpaper("first", bound, first);
    QVERIFY(!first.isDetached());
    customEditor->setWallpaper("second", bound, QImage());
    customEditor->setWallpaper("third", bound, QImage());
    QVERIFY(first.isDetached());
}

void ReaderLifecycleTests::sleepGalleryCancelsInterruptedPresses_data()
{
    QTest::addColumn<bool>("pageChanged");
    QTest::newRow("touch-cancelled") << false;
    QTest::newRow("page-changed") << true;
}

void ReaderLifecycleTests::sleepGalleryCancelsInterruptedPresses()
{
    QFETCH(bool, pageChanged);
    using Design = sleep::Design;
    QWidget window;
    window.resize(nativeSize);
    reader::SleepGallery gallery(&window,
                                 { { Design::Stock },
                                   { Design::Custom },
                                   { Design::Page },
                                   { Design::Bookmark },
                                   { Design::Seal },
                                   { Design::Letter } },
                                 Design::Stock, {}, window.size());
    gallery.setGeometry(window.rect());
    QList<Design> choices;
    gallery.chosen = [&](Design value) { choices.append(value); };
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *grid = gallery.findChild<QWidget *>("sleepGalleryGrid");
    QVERIFY(grid && grid->isVisible());
    const QPoint left(grid->width() / 4, grid->height() / 4);
    QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier, left);
    if (pageChanged) {
        auto *next = gallery.findChild<QPushButton *>("sleepGalleryNext");
        QVERIFY(next && next->isEnabled());
        next->click();
    } else {
        QPointingDevice device("Sleep gallery touch", 1, QInputDevice::DeviceType::TouchScreen,
                               QPointingDevice::PointerType::Finger,
                               QInputDevice::Capability::Position, 2, 0);
        QTouchEvent event(QEvent::TouchCancel, &device);
        QCoreApplication::sendEvent(grid, &event);
    }
    QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier, left);
    QVERIFY2(choices.isEmpty(), "An interrupted press selected a sleep screen");
    QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier, left);
    QCOMPARE(choices, QList<Design>{ pageChanged ? Design::Seal : Design::Stock });
}

void ReaderLifecycleTests::sleepGreetingEditor()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    ReaderFixture host(paths, testFonts, testPlaceholder);
    const auto state = std::make_shared<test::SleepPresentationState>();
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const QSize size(1072, 1448);
    host.open(textBook, size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), size);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QWidget *gallery = nullptr;
    QWidget *grid = nullptr;
    const auto openGallery = [&] {
        auto *settings = host.window()->findChild<QPushButton *>("readingMenuSettings");
        QVERIFY(settings);
        if (!settings->isVisible())
            QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
        QVERIFY(click(canvas, settings));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSleepScreen")));
        gallery = host.window()->findChild<QWidget *>("sleepGallery");
        QVERIFY(gallery && gallery->isVisible());
        for (int page = 0; page < 2; ++page)
            QVERIFY(click(canvas, gallery->findChild<QPushButton *>("sleepGalleryNext")));
        grid = gallery->findChild<QWidget *>("sleepGalleryGrid");
        QVERIFY(grid);
    };
    openGallery();
    QVERIFY(grid);
    const auto openEditor = [&] {
        // Night is the lower-right entry on page three. Await the real hold timer.
        QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier,
                          QPoint(grid->width() * 3 / 4, grid->height() * 3 / 4));
        const bool shown = QTest::qWaitFor([&] {
            auto *dialog = host.window()->findChild<QWidget *>("sleepGreeting");
            return dialog && dialog->isVisible();
        });
        QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier,
                            QPoint(grid->width() * 3 / 4, grid->height() * 3 / 4));
        return shown;
    };
    QVERIFY(openEditor());
    QVERIFY(gallery->isVisible());
    auto *editor = host.window()->findChild<QLineEdit *>("sleepGreetingInput");
    QVERIFY(editor);
    auto *keyboard = editor->window()
                             ->findChild<QWidget *>("sleepGreeting")
                             ->findChild<QWidget *>("widgetKeyboard");
    QVERIFY(keyboard && keyboard->isVisible());
    const auto cardBottom =
            editor->parentWidget()
                    ->mapTo(host.window(), editor->parentWidget()->rect().bottomLeft())
                    .y();
    const auto keyboardTop = keyboard->mapTo(host.window(), QPoint()).y();
    QVERIFY2(cardBottom < keyboardTop, "Greeting card overlaps the keyboard");
    const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(host.window()->grab().save(capture + "/sleep-greeting-editor.png"));
    }
    QCOMPARE(editor->maxLength(), sleep::greetingLength);
    editor->setText("  Sleep well  ");
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("sleepGreetingSave")));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepGreeting"));
    QVERIFY(!storage::readJson(paths.preferences()).contains(sleep::greetingKey));
    QVERIFY(closeSleepSettings(canvas, host));
    QCOMPARE(storage::readJson(paths.preferences()).value(sleep::greetingKey).toString(),
             QString("Sleep well"));
    grid = nullptr;
    openGallery();
    QVERIFY(grid);
    QVERIFY(openEditor());
    editor = host.window()->findChild<QLineEdit *>("sleepGreetingInput");
    QVERIFY(editor);
    QCOMPARE(editor->text(), QString("Sleep well"));
    editor->clear();
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("sleepGreetingSave")));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepGreeting"));
    QCOMPARE(storage::readJson(paths.preferences()).value(sleep::greetingKey).toString(),
             QString("Sleep well"));
    QVERIFY(openEditor());
    editor = host.window()->findChild<QLineEdit *>("sleepGreetingInput");
    editor->setText("Do not save");
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("sleepGreetingCancel")));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("sleepGreeting"));
    QVERIFY(closeSleepSettings(canvas, host));
    QVERIFY(!storage::readJson(paths.preferences()).contains(sleep::greetingKey));
}

void ReaderLifecycleTests::sleepOverlayUsesTheDimmedPage_data()
{
    QTest::addColumn<bool>("privateBook");
    QTest::newRow("reading-page") << false;
    QTest::newRow("private-opaque-page") << true;
}

// Checks partial alpha over either the reading page or the private opaque background.
void ReaderLifecycleTests::sleepOverlayUsesTheDimmedPage()
{
    QFETCH(bool, privateBook);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    const auto pngPath = directory.filePath("art.png");
    QImage art(1072, 1448, QImage::Format_ARGB32);
    art.fill(Qt::transparent);
    QPainter painter(&art);
    painter.fillRect(QRect(0, 0, art.width(), 160), QColor(255, 255, 255, 128));
    painter.end();
    QVERIFY(art.save(pngPath));
    QVERIFY(storage::writePreferences(paths.preferences(),
                                      { { sleep::preferenceKey, "overlay" } }));

    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.sleepOverlayDirectories = { directory.path() };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, art.size());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    QVERIFY(page);
    const auto clean = static_cast<ReadingPage *>(page)->snapshot(true);
    host.book()->setHideBookOnSleepScreen(privateBook);

    // The reader's overlay preload is ahead of this barrier on the engine worker.
    bool loaded = false;
    host.session()->sleepOverlay({ directory.path() }, [&](QImage) { loaded = true; });
    QTRY_VERIFY(loaded);
    const auto backdrop = host.window()->powerScreenSnapshot();
    QVERIFY(!backdrop.image.isNull());
    QVERIFY(!backdrop.dimPage);
    QCOMPARE(backdrop.tile, sleep::Tile::Bookmark);
    const QPoint transparent(5, 300);
    const QPoint translucent(5, 50);
    if (privateBook) {
        QCOMPARE(backdrop.image.pixel(transparent), qRgb(255, 255, 255));
        QCOMPARE(backdrop.image.pixel(translucent), qRgb(255, 255, 255));
        QVERIFY(backdrop.details.title.isEmpty() && backdrop.details.chapter.isEmpty());
    } else {
        QVERIFY(qGray(backdrop.image.pixel(transparent)) < qGray(clean.pixel(transparent)));
        const auto dimmed = reader::sleepScreenImage(
                clean, {}, {}, false, -1, reader::SleepStatus::Sleeping, true, sleep::Tile::None);
        const int before = qGray(dimmed.pixel(translucent));
        QVERIFY(qAbs(qGray(backdrop.image.pixel(translucent)) - (before + 255) / 2) <= 1);
    }
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    QCOMPARE(state->presented, 1);
    QCOMPARE(state->image.pixel(translucent), backdrop.image.pixel(translucent));
    QVERIFY(state->image != backdrop.image);
    const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(state->image.save(capture + "/translucent-overlay.png"));
    }
    host.window()->wakeReader();
}

void ReaderLifecycleTests::sleepCoverFitsWithoutCroppingOrDimming()
{
    QImage cover(80, 40, QImage::Format_RGB32);
    cover.fill(Qt::green);
    cover.setPixel(0, 0, qRgb(255, 0, 0));
    const auto original = cover.copy();
    for (const bool dark : { false, true }) {
        const auto background = reader::sleepCoverBackground(cover, { 800, 1200 });
        QCOMPARE(background.size(), QSize(800, 1200));
        QCOMPARE(background.pixel(0, 0), qRgb(0, 0, 0));
        QCOMPARE(background.pixel(799, 1199), qRgb(0, 0, 0));
        QCOMPARE(background.pixel(400, 600), qRgb(0, 255, 0));
        QCOMPARE(background.pixel(0, 400), qRgb(255, 0, 0));
        QCOMPARE(background.pixel(799, 799), qRgb(0, 255, 0));
        const auto frame = reader::sleepScreenImage(background, "42% read", "3 h 37 min to go",
                                                    dark, 67, reader::SleepStatus::Charging, false);
        QCOMPARE(frame.pixel(400, 600), background.pixel(400, 600));
        QCOMPARE(frame.pixel(0, 0), background.pixel(0, 0));
    }
    QCOMPARE(cover, original);
    const auto sideBorders = reader::sleepCoverBackground(cover, { 120, 40 });
    QCOMPARE(sideBorders.pixel(0, 20), qRgb(0, 0, 0));
    QCOMPARE(sideBorders.pixel(119, 20), qRgb(0, 0, 0));
    QCOMPARE(sideBorders.pixel(60, 20), qRgb(0, 255, 0));
    QImage transparent(80, 40, QImage::Format_ARGB32);
    transparent.fill(Qt::transparent);
    QCOMPARE(reader::sleepCoverBackground(transparent, { 80, 40 }).pixel(40, 20), qRgb(0, 0, 0));
    QVERIFY(reader::sleepCoverBackground({}, { 800, 1200 }).isNull());
    QVERIFY(reader::sleepCoverBackground(cover, {}).isNull());
    QVERIFY(reader::sleepCoverBackground(cover, { 4096, 4096 }).isNull());
}

void ReaderLifecycleTests::sleepCoverDecodingIsBoundedAndHonorsSourceCancellation()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QImage cover;
    int completed = 0;
    host.session()->coverImage({ 60, 90 },
                               [&](QImage image, QFileInfo) {
                                   cover = std::move(image);
                                   ++completed;
                               },
                               {});
    QTRY_COMPARE(completed, 1);
    QCOMPARE(cover.size(), QSize(60, 30));
    QVERIFY(qGreen(cover.pixel(5, 5)) > qBlue(cover.pixel(5, 5)));
    QVERIFY(qBlue(cover.pixel(55, 5)) > qGreen(cover.pixel(55, 5)));
    QTemporaryDir nativeCover;
    QVERIFY(nativeCover.isValid());
    const auto nativePath = nativeCover.path() + "/native.png";
    QImage nativeImage(40, 60, QImage::Format_RGB32);
    nativeImage.fill(Qt::red);
    QVERIFY(nativeImage.save(nativePath));
    QFileInfo provenance;
    bool nativeDone = false;
    host.session()->coverImage(
            { 2048, 2048 },
            [&](QImage image, QFileInfo source) {
                cover = std::move(image);
                provenance = std::move(source);
                nativeDone = true;
            },
            nativePath);
    QTRY_VERIFY(nativeDone);
    QCOMPARE(cover.size(), nativeImage.size());
    QCOMPARE(provenance.absoluteFilePath(), nativePath);
    nativeDone = false;
    host.session()->coverImage(
            { 60, 90 },
            [&](QImage image, QFileInfo source) {
                cover = std::move(image);
                provenance = std::move(source);
                nativeDone = true;
            },
            nativePath, true);
    QTRY_VERIFY(nativeDone);
    QCOMPARE(cover.size(), QSize(60, 30));
    QVERIFY(provenance.filePath().isEmpty());
    QFile corrupt(nativePath);
    QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
    corrupt.write("broken PNG");
    corrupt.close();
    nativeDone = false;
    host.session()->coverImage(
            { 2048, 2048 },
            [&](QImage image, QFileInfo source) {
                cover = std::move(image);
                provenance = std::move(source);
                nativeDone = true;
            },
            nativePath);
    QTRY_VERIFY(nativeDone);
    QVERIFY(!cover.isNull());
    QVERIFY(provenance.filePath().isEmpty());
    host.session()->coverImage({ 4096, 4096 },
                               [&](QImage image, QFileInfo) {
                                   cover = std::move(image);
                                   ++completed;
                               },
                               {});
    QTRY_COMPARE(completed, 2);
    QVERIFY(cover.isNull());
    host.session()->coverImage({ 2048, 2048 },
                               [&](QImage image, QFileInfo) {
                                   cover = std::move(image);
                                   ++completed;
                               },
                               {});
    host.session()->cancelSource();
    QTRY_COMPARE(completed, 3);
    QVERIFY(cover.isNull());
}
