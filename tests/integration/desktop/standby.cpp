#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "platform/api/battery_usage.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/style/private_text.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::standbyWaitsForQueuedWrites_data()
{
    QTest::addColumn<QString>("write");
    QTest::newRow("setting") << QString("setting");
    QTest::newRow("word") << QString("word");
}

// Standby waits while any write is queued on the shared writer thread,
// such as a settings change or a looked-up word on a slow card.
void DesktopTests::standbyWaitsForQueuedWrites()
{
    QFETCH(QString, write);
    Fixture fixture(false, false, false, true, false, false,
                    [](ReaderHostServices &services) { defineEveryWord(services); });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    // Reading the fixture state saves a checkpoint and waits for the
    // writer, so everything that needs it happens before the writer is held.
    const auto point = fixture.wordPoint();
    if (write == "setting") {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsDisplay"));
        QVERIFY(fixture.press("settingsDisplay"));
        QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
    }
    QTRY_VERIFY(reader->flushBeforeStandby());
    // Holds the shared writer thread, so the write stays queued.
    QSemaphore release;
    storage::RecordWriter blocker;
    const auto unblock = qScopeGuard([&] { release.release(); });
    blocker.post(
            [&] {
                release.acquire();
                return true;
            },
            {});
    if (write == "setting") {
        QVERIFY(fixture.press("settingsDarkMode"));
        QTRY_VERIFY(ui::darkTheme(fixture.widget("settingsDarkMode")));
        QVERIFY(!storage::readJson(fixture.paths.preferences()).value("dark_mode").toBool());
        QVERIFY(fixture.press("settingsClose"));
        QVERIFY(reader->pendingStorageSave());
    } else {
        QVERIFY(fixture.selectWord(page, point));
        QTRY_VERIFY(fixture.visible("dictionary"));
        auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
        QVERIFY(save);
        QTRY_VERIFY(save->isChecked());
    }
    QVERIFY2(!reader->flushBeforeStandby(),
             qPrintable("Standby was allowed while a " + write + " was being written"));
    release.release();
    if (write == "setting") {
        // The writer is idle, but the GUI has not handled the result yet.
        QVERIFY(storage::drainWriterThread());
        QVERIFY(reader->pendingStorageSave());
        QVERIFY(!reader->flushBeforeStandby());
    }
    QTRY_VERIFY(reader->flushBeforeStandby());
    if (write == "setting") {
        QVERIFY(storage::readJson(fixture.paths.preferences()).value("dark_mode").toBool());
    } else {
        bool saved = false;
        SavedWords words(fixture.paths.directory);
        words.load({}, [&](bool ok, const QVector<SavedWord> &loaded) {
            saved = ok && !loaded.isEmpty();
        });
        QTRY_VERIFY(saved);
    }
}

void DesktopTests::settingsViewsFollowResize_data()
{
    QTest::addColumn<QByteArray>("view");
    for (const char *view : { "sleepGallery", "sleepEditor", "newBookPresets", "allPresets" })
        QTest::newRow(view) << QByteArray(view);
}

// Checks that a full-screen settings view stays inside a window that becomes narrower.
void DesktopTests::settingsViewsFollowResize()
{
    QFETCH(QByteArray, view);
    const auto state = std::make_shared<test::SleepPresentationState>();
    Fixture fixture(false, false, false, true, false, false, [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    auto *reader = fixture.window.readerWindow();
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    fixture.window.resize(1600, 900);
    QTRY_VERIFY(reader->readyForPresentation());
    QVERIFY(fixture.press("readingPage"));
    const char *name = "textPresetGallery", *close = "textPresetGalleryClose";
    if (view == "allPresets") {
        QTRY_VERIFY(fixture.visible("navigationText"));
        QVERIFY(fixture.press("navigationText"));
        QTRY_VERIFY(fixture.visible("textPresetToggle"));
        QVERIFY(fixture.press("textPresetToggle"));
        QTRY_VERIFY(fixture.visible("textPresetAll"));
        QVERIFY(fixture.press("textPresetAll"));
    } else {
        QVERIFY(fixture.press("readingMenuSettings"));
        if (view == "newBookPresets") {
            QVERIFY(fixture.press("settingsDefaults"));
            QVERIFY(revealSettingsOption(fixture, "settingsTextForNewBooks"));
            QVERIFY(fixture.press("settingsTextForNewBooks"));
        } else {
            QVERIFY(fixture.press("settingsSystem"));
            QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
            QVERIFY(fixture.press("settingsSleepScreen"));
            QTRY_VERIFY(fixture.visible("sleepGallery"));
            name = "sleepGallery";
            close = "sleepGalleryClose";
            if (view == "sleepEditor") {
                while (fixture.widget("sleepGalleryPrevious")->isEnabled())
                    QVERIFY(fixture.press("sleepGalleryPrevious"));
                auto *grid = fixture.widget("sleepGalleryGrid");
                QVERIFY(fixture.click(grid, QPoint(grid->width() * 3 / 4, grid->height() / 4)));
                name = "sleepEditor";
                close = "sleepEditorDone";
            }
        }
    }
    QTRY_VERIFY(fixture.visible(name));
    const int width = reader->width();
    fixture.window.resize(fixture.window.minimumWidth(), 900);
    QTRY_VERIFY(reader->width() < width);
    QTRY_VERIFY(reader->readyForPresentation());
    auto *panel = fixture.widget(name);
    QVERIFY(panel && panel->isVisible());
    QCOMPARE(panel->width(), reader->width());
    const auto *button = fixture.widget(close);
    QVERIFY(button && button->isVisible());
    QVERIFY(reader->rect().contains(QRect(button->mapTo(reader, QPoint()), button->size())));
    QVERIFY(fixture.press(close));
    QTRY_VERIFY(!fixture.visible(name));
}

void DesktopTests::sleepEditorImages_data()
{
    QTest::addColumn<bool>("save");
    QTest::newRow("overlay-while-editing") << false;
    QTest::newRow("cover-after-done") << true;
}

// Decodes that finish after opening or saving Custom reach the visible preview.
void DesktopTests::sleepEditorImages()
{
    QFETCH(bool, save);
    QTemporaryDir images;
    QVERIFY(images.isValid());
    QImage art(320, 420, QImage::Format_ARGB32);
    art.fill(QColor(84, 84, 84));
    art.setPixelColor(0, 0, Qt::transparent);
    const auto path = images.filePath("art.png");
    QVERIFY(art.save(path));
    const auto state = std::make_shared<test::SleepPresentationState>();
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        if (save)
            services.lifecycle.coverImagePath = path;
        else
            services.lifecycle.sleepOverlayDirectories = { images.path() };
        services.lifecycle.showStockSleepScreen = true;
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    });
    QVERIFY(fixture.prepared);
    auto options = storage::readJson(fixture.paths.preferences());
    sleep::setDesign(options, sleep::Design::Page);
    sleep::Custom custom;
    custom.sleep = { save ? sleep::Mode::Cover : sleep::Mode::Overlay, sleep::Design::Cover };
    sleep::setCustom(options, custom);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), options));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
    auto *setting = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsSleepScreen"));
    QVERIFY(setting);
    // Keep these actions on one event-loop turn, before the worker can deliver its image.
    setting->click();
    auto *gallery = dynamic_cast<reader::SleepGallery *>(fixture.widget("sleepGallery"));
    QVERIFY(gallery && gallery->chosen);
    gallery->chosen(sleep::Design::Custom);
    if (save) {
        auto *done = qobject_cast<QPushButton *>(fixture.widget("sleepEditorDone"));
        QVERIFY(done);
        done->click();
        QVERIFY(!fixture.visible("sleepEditor"));
    }
    auto *preview = fixture.widget(save ? "sleepGalleryGrid" : "sleepEditorPreview");
    QVERIFY(preview && preview->isVisible());
    const auto center = [=] {
        const auto image = preview->grab().toImage();
        // Custom is the top-right gallery tile.
        return image.pixelColor(save ? QPoint(image.width() * 3 / 4, image.height() / 5)
                                     : image.rect().center());
    };
    const auto color = art.pixelColor(120, 120);
    QVERIFY(center() != color);
    QTRY_COMPARE_WITH_TIMEOUT(center(), color, 3000);
}

// Accents must not shift the baseline of either state tab.
void DesktopTests::sleepEditorTabs()
{
    reader::SleepEditor::Setup setup;
    setup.custom.same = false;
    reader::SleepEditor editor(nullptr, setup);
    editor.resize(720, 1600);
    editor.show();
    for (const auto *name : { "sleepEditorSleeping", "sleepEditorPoweredOff" }) {
        auto *tab = editor.findChild<QPushButton *>(name);
        QVERIFY(tab && tab->isVisible());
        const auto lastInk = [&](const QString &text) {
            tab->setText(text);
            const auto image = tab->grab().toImage();
            const auto paper = image.pixel(8, 8);
            for (int y = image.height() - 8; y >= 8; --y)
                for (int x = 8; x < image.width() - 8; ++x)
                    if (image.pixel(x, y) != paper)
                        return y;
            return -1;
        };
        const int baseline = lastInk("HH");
        QVERIFY(baseline > 0);
        QCOMPARE(lastInk("ÁH"), baseline);
    }
}

// Both choices fill the gap between the arrows and keep the count when a filename is elided.
void DesktopTests::sleepEditorLabels()
{
    const QString file = "A long wallpaper name for the reading page in winter.png";
    reader::SleepEditor::Setup setup;
    setup.custom.sleep = { sleep::Mode::Wallpaper, sleep::Design::Random, file };
    reader::SleepEditor editor(nullptr, setup);
    editor.setWallpapers({ file });
    editor.resize(ui::px(720), ui::px(1600));
    editor.show();
    for (const QString &name : { QString("sleepEditorBackdrop"), QString("sleepEditorStatus") }) {
        auto *label = editor.findChild<QLabel *>(name);
        auto *previous = editor.findChild<QPushButton *>(name + "Previous");
        auto *next = editor.findChild<QPushButton *>(name + "Next");
        QVERIFY(label && previous && next);
        QCOMPARE(label->geometry().left(), previous->geometry().right() + 1);
        QCOMPARE(label->geometry().right() + 1, next->geometry().left());
        QCOMPARE(label->height(), previous->height());
        QVERIFY(label->alignment().testFlag(Qt::AlignHCenter));
        const auto image = label->grab().toImage();
        const auto ink = label->palette().color(QPalette::WindowText);
        for (auto *arrow : { previous, next }) {
            const auto button = arrow->grab().toImage();
            const int join = arrow == previous ? button.width() - 1 : 0;
            QCOMPARE(button.pixelColor(join, 0), ink);
            QCOMPARE(button.pixelColor(join, button.height() - 1), ink);
        }
        QCOMPARE(image.pixelColor(image.width() / 2, 0), ink);
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() - 1), ink);
    }
    const auto *background = editor.findChild<QLabel *>("sleepEditorBackdrop");
    QVERIFY(background->text().endsWith("… (5 of 6)"));
    QVERIFY(ui::interfaceTextWidth(background->text(), background->font())
            <= background->contentsRect().width());
    editor.resize(ui::px(1600), ui::px(720));
    QCOMPARE(background->text(), file + " (5 of 6)");
}

void DesktopTests::sleepRandomStatusSelection()
{
    const auto state = std::make_shared<test::SleepPresentationState>();
    Fixture fixture(false, false, false, true, false, false, [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
    auto *setting = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsSleepScreen"));
    QVERIFY(setting);
    QVERIFY(fixture.press("settingsSleepScreen"));
    QTRY_VERIFY(fixture.visible("sleepGallery"));
    while (fixture.widget("sleepGalleryPrevious")->isEnabled())
        QVERIFY(fixture.press("sleepGalleryPrevious"));
    const auto openCustom = [&fixture] {
        auto *grid = fixture.widget("sleepGalleryGrid");
        return grid && fixture.click(grid, QPoint(grid->width() * 3 / 4, grid->height() / 4));
    };
    QVERIFY(openCustom());
    QTRY_VERIFY(fixture.visible("sleepEditorStatus"));
    QVERIFY(fixture.press("sleepEditorBackdropNext"));
    QVERIFY(fixture.press("sleepEditorStatusPrevious"));
    QCOMPARE(labelText(fixture, "sleepEditorStatus"), QString("Random status (2 of 8)"));
    QCOMPARE(labelText(fixture, "sleepEditorBackdrop"), QString("Reading page (2 of 5)"));
    QVERIFY(fixture.press("sleepEditorSame"));
    QVERIFY(fixture.press("sleepEditorBackdropNext"));
    QVERIFY(fixture.press("sleepEditorBackdropNext"));
    QCOMPARE(labelText(fixture, "sleepEditorBackdrop"), QString("Random wallpaper (4 of 5)"));
    QCOMPARE(labelText(fixture, "sleepEditorStatus"), QString("Random status (2 of 8)"));
    QVERIFY(fixture.press("sleepEditorStatusNext"));
    QVERIFY(fixture.press("sleepEditorDone"));
    QTRY_VERIFY(!fixture.widget("sleepEditor"));
    QVERIFY(fixture.press("sleepGalleryClose"));
    QTRY_VERIFY(!fixture.widget("sleepGallery"));
    QCOMPARE(setting->caption(), strings::get("sleep.design_custom").toUpper());
    QVERIFY(sleep::design(storage::readJson(fixture.paths.preferences())) != sleep::Design::Custom);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    const auto saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(sleep::design(saved), sleep::Design::Custom);
    const auto custom = sleep::custom(saved);
    QVERIFY(!custom.same);
    QCOMPARE(custom.sleep.status, sleep::Design::Random);
    QCOMPARE(custom.sleep.backdrop, sleep::Mode::Page);
    QCOMPARE(custom.off.status, sleep::Design::Bookmark);
    QCOMPARE(custom.off.backdrop, sleep::Mode::Wallpaper);
    QVERIFY(custom.off.wallpaper.isEmpty());

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
    QVERIFY(fixture.press("settingsSleepScreen"));
    QTRY_VERIFY(fixture.visible("sleepGallery"));
    QVERIFY(openCustom());
    QTRY_VERIFY(fixture.visible("sleepEditorStatus"));
    QCOMPARE(labelText(fixture, "sleepEditorStatus"), QString("Random status (2 of 8)"));
    QCOMPARE(labelText(fixture, "sleepEditorBackdrop"), QString("Reading page (2 of 5)"));
    QVERIFY(fixture.press("sleepEditorPoweredOff"));
    QCOMPARE(labelText(fixture, "sleepEditorStatus"), QString("Bookmark (3 of 8)"));
    QCOMPARE(labelText(fixture, "sleepEditorBackdrop"), QString("Random wallpaper (4 of 5)"));
}

void DesktopTests::settingsSleepPrivacy()
{
    const auto state = std::make_shared<test::SleepPresentationState>();
    Fixture fixture(false, false, false, true, false, false, [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    const QString otherBook = fixture.paths.directory + "/other.epub";
    QVERIFY(copyAsOtherBook(book, otherBook));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    const auto open = [&](const QString &path) {
        const int before = opened.count();
        fixture.window.openBook(path);
        return QTest::qWaitFor(
                [&] { return opened.count() > before && !fixture.state().value("busy").toBool(); },
                10000);
    };
    const auto show = [&] {
        return fixture.press("readingPage") && fixture.press("readingMenuSettings")
                && fixture.press("settingsSystem")
                && revealSettingsOption(fixture, "settingsHideBookOnSleepScreen");
    };
    const auto checked = [&] {
        return qobject_cast<QCheckBox *>(fixture.widget("settingsHideBookOnSleepScreen"))
                ->isChecked();
    };
    QVERIFY(open(book));
    QVERIFY(show());
    QVERIFY(!checked());
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!storage::readPreferences(fixture.paths.preferences())
                     .object.contains("hide_book_on_sleep_screen"));
    QVERIFY(open(otherBook));
    QVERIFY(show());
    QVERIFY(!checked());
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(open(book));
    QVERIFY(show());
    QVERIFY(checked());
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(open(otherBook));
    QVERIFY(show());
    QVERIFY(checked());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(open(book));
    QVERIFY(show());
    QVERIFY(!checked());
}

void DesktopTests::settingsStandby_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("supported");
    QTest::newRow("light-supported") << false << true;
    QTest::newRow("dark-supported") << true << true;
    QTest::newRow("unsupported") << false << false;
}

void DesktopTests::settingsStandby()
{
    QFETCH(bool, dark);
    QFETCH(bool, supported);
    Fixture fixture(dark, false, false, true, false, false,
                    [supported](ReaderHostServices &services) {
                        services.lifecycle.readerStandbySupported = supported;
                    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(!fixture.widget("settingsPowerOptions"));
    QVERIFY(revealSettingsOption(fixture, "settingsPowerSavings"));
    QVERIFY(fixture.press("settingsPowerSavings"));
    QVERIFY(fixture.visible("settingsPagination"));
    QVERIFY(!fixture.widget("settingsWifiPowerSaver"));
    QVERIFY(!fixture.widget("settingsBatteryInformation"));
    auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsDisableReaderStandby"));
    QCOMPARE(bool(option), supported);
    if (!supported) {
        QVERIFY(!fixture.widget("settingsPowerStandbyHeading"));
        QVERIFY(!fixture.widget("settingsPowerBatteryHeading"));
        QVERIFY(!fixture.widget("settingsPowerOptimizationsHeading"));
        QVERIFY(!fixture.widget("settingsStandbyConfirmation"));
        return;
    }
    QVERIFY(revealSettingsOption(fixture, "settingsDisableReaderStandby"));
    QVERIFY(!option->isChecked());
    QVERIFY(fixture.press("settingsDisableReaderStandby"));
    QTRY_VERIFY(fixture.visible("settingsStandbyConfirmation"));
    QVERIFY(!option->isChecked());
    QVERIFY(fixture.press("settingsKeepReaderStandby"));
    QVERIFY(!fixture.visible("settingsStandbyConfirmation"));
    QVERIFY(!option->isChecked());
    QVERIFY(fixture.press("settingsDisableReaderStandby"));
    QVERIFY(fixture.press("settingsConfirmDisableStandby"));
    QVERIFY(option->isChecked());
    QVERIFY(!fixture.visible("settingsStandbyConfirmation"));
    QVERIFY(!storage::readJson(fixture.paths.preferences())
                     .value("disable_reader_standby")
                     .toBool());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("disable_reader_standby"),
                 QJsonValue(true));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsPowerSavings"));
    QVERIFY(fixture.press("settingsPowerSavings"));
    QVERIFY(revealSettingsOption(fixture, "settingsDisableReaderStandby"));
    option = qobject_cast<QCheckBox *>(fixture.widget("settingsDisableReaderStandby"));
    QVERIFY(option && option->isChecked());
    QVERIFY(!fixture.visible("settingsStandbyConfirmation"));
    QVERIFY(fixture.press("settingsDisableReaderStandby"));
    QVERIFY(!option->isChecked());
    QVERIFY(!fixture.visible("settingsStandbyConfirmation"));
    // Closing Settings with an unanswered warning must not disable standby.
    QVERIFY(fixture.press("settingsDisableReaderStandby"));
    QTRY_VERIFY(fixture.visible("settingsStandbyConfirmation"));
    auto *close = qobject_cast<QPushButton *>(fixture.widget("settingsClose"));
    QVERIFY(close);
    close->click();
    QTRY_VERIFY(!fixture.visible("settingsStandbyConfirmation"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("disable_reader_standby"),
                 QJsonValue(false));
}

void DesktopTests::settingsBatteryHistory()
{
    QVector<BatteryHistoryReply> requests;
    int percent = 73;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.hardware.battery = [&] { return BatteryStatus{ percent, false, false }; };
        services.diagnostics.batteryReport = [&] {
            BatteryReport report;
            report.percent = percent;
            report.unplugged = true;
            report.current.reading = { 12240000, 14 };
            report.session = report.current;
            report.session.until = 720 * BatteryUsage::hour;
            report.timeline.append(
                    BatteryPoint{ report.session.until, percent, BatteryPoint::Interval::Awake });
            return report;
        };
        services.diagnostics.batteryHistory = [&](BatteryHistoryReply done) {
            requests.append(std::move(done));
        };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsPowerSavings"));
    QVERIFY(fixture.press("settingsPowerSavings"));
    QVERIFY(fixture.press("settingsBatteryInformation"));
    QTRY_VERIFY(fixture.visible("batteryTimeline"));
    const auto caption = [&](const char *name) {
        return fixture.widget(name)->accessibleDescription();
    };
    QTRY_COMPARE(requests.size(), 1);
    requests.takeFirst()(false, {});
    QCOMPARE(caption("batteryTimeline"), QString("73%"));
    QCOMPARE(caption("batteryTotalReading"), QString("– · – · –"));
    QVERIFY(caption("batteryReading").contains("14%"));

    // A failed read can be retried. Two taps can leave two reads in flight.
    percent = 72;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(caption("batteryTimeline"), QString("72%"));
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_COMPARE(requests.size(), 2);
    BatteryUsage previous;
    previous.reading = { 72000000, 84 };
    previous.until = 720 * BatteryUsage::hour;
    requests.takeLast()(true, previous);
    QTRY_VERIFY(caption("batteryTotalReading").contains("98%"));

    // The earlier completion must not overwrite the accepted history.
    previous.reading = { 3600000, 3 };
    requests.takeFirst()(true, previous);
    QVERIFY(fixture.press("batteryTimeline"));
    QCOMPARE(requests.size(), 0);
    QVERIFY(caption("batteryTotalReading").contains("98%"));
}
