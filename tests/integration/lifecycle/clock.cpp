#include "ui/controls/indicators/battery_indicator.h"
#include "ui/controls/page_scrubber.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// The reader wakes once a minute, just after the minute changes, with a
// precise timer. A timer that fires early only re-arms; the minute work
// runs once.
void ReaderLifecycleTests::minuteClock()
{
    auto paths = testPaths();
    int timeOfDay = 10 * 3600000 + 30000;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&timeOfDay](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [&timeOfDay] { return testLocalTime(timeOfDay); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QVERIFY(presented);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *timer = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(timer && timer->isActive() && timer->isSingleShot());
    QCOMPARE(timer->timerType(), Qt::PreciseTimer);
    QCOMPARE(timer->interval(), 30050);
    int ticks = 0;
    host.window()->minuteTicked = [&ticks] { ++ticks; };
    // An early fire at 10:00:59.640 re-arms for the rest of the minute.
    timeOfDay = 10 * 3600000 + 59640;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 0);
    QVERIFY(timer->isActive());
    QCOMPARE(timer->interval(), 410);
    // The fire after the minute changes runs the minute work once.
    timeOfDay = 10 * 3600000 + 60050;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 1);
    QCOMPARE(timer->interval(), 60000);
    timeOfDay = 10 * 3600000 + 60060;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 1);
    // Midnight is a new minute too.
    timeOfDay = 23 * 3600000 + 59 * 60000 + 30000;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 2);
    timeOfDay = 50;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 3);
    QCOMPARE(timer->interval(), 60000);
    // The wall clock advances during standby while the Qt timer is paused.
    timeOfDay += 120000;
    host.window()->resumeReadingClock();
    QTRY_COMPARE(ticks, 4);
    host.window()->resumeReadingClock();
    QCOMPARE(timer->interval(), 60000);
    QCOMPARE(ticks, 4);
}

void ReaderLifecycleTests::clockRestsWithoutConsumers_data()
{
    QTest::addColumn<QJsonObject>("preferences");
    QTest::addColumn<bool>("clockShown");
    QTest::newRow("phone") << QJsonObject{ { "header_footer", "phone" } } << false;
    QJsonObject layout{ { "header_size", "off" },
                        { "top_left", "book_time_left" },
                        { "footer_size", "off" },
                        { "bottom_center", "chapter_time_left" } };
    const auto custom = [&] {
        return QJsonObject{ { "header_footer", "custom" }, { "header_footer_custom", layout } };
    };
    QTest::newRow("hidden-time-left") << custom() << false;
    layout["header_size"] = "medium";
    layout["top_left"] = "time";
    QTest::newRow("clock-with-hidden-time-left") << custom() << true;
}

// Checks that the minute clock rests while no strip field, menu or host needs it, and that only a visible consumer asks for the reading pace.
void ReaderLifecycleTests::clockRestsWithoutConsumers()
{
    QFETCH(QJsonObject, preferences);
    QFETCH(bool, clockShown);
    auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    int timeOfDay = 10 * 3600000 + 30000;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&timeOfDay](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [&timeOfDay] { return testLocalTime(timeOfDay); };
    };
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *timer = host.window()->findChild<QTimer *>("clockTimer");
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    auto *menu = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    QVERIFY(timer && page && menu);
    // The disabled strips need neither the clock nor reading pace.
    QCOMPARE(timer->isActive(), clockShown);
    QCOMPARE(host.progress->minuteTicks, 0);

    // The menu shows a clock, so it starts the timer and asks for the pace.
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(menu->isVisible());
    QVERIFY(timer->isActive());
    QCOMPARE(timer->interval(), 30050);
    QCOMPARE(host.progress->minuteTicks, 1);
    timeOfDay = 10 * 3600000 + 60050;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(host.progress->minuteTicks, 2);
    QVERIFY(timer->isActive());

    // Once the menu closes, only the visible clock still needs a tick.
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(!menu->isVisible());
    timeOfDay = 10 * 3600000 + 120050;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(host.progress->minuteTicks, 2);
    QCOMPARE(timer->isActive(), clockShown);

    // A host with minute work keeps the clock, but not the pace query.
    int ticks = 0;
    host.window()->minuteTicked = [&ticks] { ++ticks; };
    host.window()->hide();
    host.window()->show();
    QTRY_VERIFY(timer->isActive());
    timeOfDay = 10 * 3600000 + 180050;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(ticks, 1);
    QCOMPARE(host.progress->minuteTicks, 2);
    QVERIFY(timer->isActive());
}

// Checks that a strip field with time left asks for the reading pace on each minute tick.
void ReaderLifecycleTests::clockAsksPaceForTimeLeft()
{
    auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(),
                                      QJsonObject{ { "header_footer", "custom" },
                                                   { "header_footer_custom",
                                                     QJsonObject{ { "top_left", "book_time_left" },
                                                                  { "top_right", "time" } } } }));
    int timeOfDay = 10 * 3600000 + 30000;
    int clockReads = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.clock = [&] {
            ++clockReads;
            return QTime::fromMSecsSinceStartOfDay(timeOfDay).toString("HH:mm");
        };
        services.lifecycle.localDateTime = [&timeOfDay] { return testLocalTime(timeOfDay); };
    };
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *timer = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(timer && timer->isActive());
    const int before = host.progress->minuteTicks;
    timeOfDay = 10 * 3600000 + 60050;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(host.progress->minuteTicks, before + 1);
    auto *page = dynamic_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page && page->headerText().contains("10:01"));
    const int stripReads = clockReads;
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    auto *menuClock = host.window()->findChild<QLabel *>("menuClock");
    QTRY_VERIFY(menuClock && menuClock->isVisible());
    QCOMPARE(menuClock->text(), QStringLiteral("10:01"));
    QCOMPARE(clockReads, stripReads);
}

void ReaderLifecycleTests::liveBatteryIndicators_data()
{
    QTest::addColumn<bool>("zen");
    QTest::newRow("normal-menu") << false;
    QTest::newRow("zen-menu") << true;
}

void ReaderLifecycleTests::liveBatteryIndicators()
{
    QFETCH(bool, zen);
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            QJsonObject{ { "zen_mode", zen },
                         { "header_footer", "custom" },
                         { "header_footer_custom",
                           QJsonObject{ { "top_left", "nothing" },
                                        { "top_center", "battery_warning" },
                                        { "top_right", "battery_percent" } } } }));
    BatteryStatus status{ 21, false, false };
    int reads = 0;
    std::function<void()> changed;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [] { return testLocalTime(7 * 3600000); };
        services.hardware.battery = [&] {
            ++reads;
            return status;
        };
        services.hardware.observeBattery = [&](QObject *, std::function<void()> notify) {
            changed = std::move(notify);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    // The shorter viewport puts the battery choices on a later chooser page.
    const QSize viewport = zen ? nativeSize : QSize(900, 1200);
    host.open(textBook, viewport);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), viewport);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = dynamic_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *menu = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *indicator = dynamic_cast<ui::BatteryIndicator *>(
            host.window()->findChild<QWidget *>("menuBattery"));
    QVERIFY(page && menu && indicator && changed);
    QVERIFY(!menu->isVisible());
    const int startingPage = host.session()->page();
    const auto notify = [&](int percent, bool charging) {
        status = { percent, charging, false };
        const int before = reads;
        // The notification is synchronous. Opening Layout can also queue
        // an independent preview completion that refreshes the reader.
        changed();
        QCOMPARE(reads, before + 1);
    };
    const auto &field = page->slotContents[2];
    QVERIFY(field.batteryIcon && !field.charging);
    QCOMPARE(field.battery, 21);
    const auto unplugged = page->headerImage();
    notify(21, true);
    QVERIFY(field.charging);
    const auto plugged = page->headerImage();
    QVERIFY(plugged != unplugged);
    notify(21, false);
    QVERIFY(!field.charging);
    QCOMPARE(page->headerImage(), unplugged);
    if (!zen) {
        auto *viewer =
                dynamic_cast<ImageViewer *>(host.window()->findChild<QWidget *>("imageViewer"));
        QVERIFY(viewer);
        viewer->setGeometry(host.window()->rect());
        viewer->open();
        QVERIFY(viewer->isVisible());
        QVERIFY(!page->visibleRegion().intersects(page->headerTextRect()));
        notify(21, true);
        viewer->closeImage();
        QVERIFY(!viewer->isVisible());
        QCOMPARE(page->headerImage(), plugged);
        notify(21, false);
        QCOMPARE(page->headerImage(), unplugged);
    }

    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(menu->isVisible());
    QCOMPARE(indicator->isVisible(), !zen);
    notify(20, true);
    QVERIFY(indicator->isVisible());
    QCOMPARE(indicator->level(), 20);
    QVERIFY(indicator->accessibleName().contains(strings::get("components.charging")));
    notify(20, false);
    QVERIFY(indicator->isVisible());
    QVERIFY(!indicator->accessibleName().contains(strings::get("components.charging")));
    notify(21, false);
    QCOMPARE(indicator->isVisible(), !zen);
    if (!zen) {
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationLayout")));
        auto *preview = host.window()->findChild<QWidget *>("appearancePreview");
        QVERIFY(preview && preview->isVisible());
        const auto layoutUnplugged = preview->grab().toImage();
        notify(21, true);
        QVERIFY(preview->grab().toImage() != layoutUnplugged);
        notify(21, false);
        QCOMPARE(preview->grab().toImage(), layoutUnplugged);
        QVERIFY(click(canvas, host.window()->findChild<QWidget *>("headerFooter")));
        auto *slot = host.window()->findChild<QPushButton *>("headerFooterSlot2");
        QVERIFY(slot && slot->isVisible());
        notify(46, false);
        QVERIFY(slot->accessibleName().contains(strings::percentage(46)));
        const auto slotUnplugged = slot->grab().toImage();
        notify(46, true);
        QVERIFY(slot->grab().toImage() != slotUnplugged);
        notify(46, false);
        QCOMPARE(slot->grab().toImage(), slotUnplugged);

        auto *warningSlot = host.window()->findChild<QPushButton *>("headerFooterSlot1");
        QVERIFY(warningSlot && warningSlot->isVisible());
        const auto &warning = page->slotContents[1];
        const auto warningSample = warningSlot->grab().toImage();
        QVERIFY(warningSlot->accessibleName().contains(strings::percentage(15)));
        QVERIFY(warning.empty());
        const auto isDimmed = [](const QImage &sample, const QImage &live) {
            if (sample.size() != live.size())
                return false;
            bool lighter = false;
            for (int y = 0; y < sample.height(); ++y) {
                for (int x = 0; x < sample.width(); ++x) {
                    const int difference = qGray(sample.pixel(x, y)) - qGray(live.pixel(x, y));
                    if (difference < 0)
                        return false;
                    lighter |= difference > 0;
                }
            }
            return lighter;
        };
        notify(15, false);
        QVERIFY(isDimmed(warningSample, warningSlot->grab().toImage()));
        notify(19, true);
        QVERIFY(warning.batteryIcon && warning.charging);
        QCOMPARE(warning.text, strings::percentage(19));
        QVERIFY(warningSlot->accessibleName().contains(warning.text));
        QVERIFY(warningSlot->grab().toImage() != warningSample);
        notify(20, true);
        QVERIFY(warning.empty());
        QCOMPARE(warningSlot->grab().toImage(), warningSample);

        notify(46, false);
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("headerFooterSlot0")));
        auto *counter = host.window()->findChild<QLabel *>("headerFooterFieldsPage");
        auto *title = host.window()->findChild<QLabel *>("headerFooterChooserTitle");
        auto *selected = host.window()->findChild<QAbstractButton *>("headerFooterField_nothing");
        auto *sample =
                host.window()->findChild<QAbstractButton *>("headerFooterField_battery_percent");
        QVERIFY(counter && title && selected && sample && selected->isChecked());
        const auto firstPage = counter->text();
        const auto selectedSlot = title->text();
        auto *next = host.window()->findChild<QPushButton *>("headerFooterFieldsNext");
        const auto reveal = [&](QWidget *row) {
            for (int i = 0; !row->isVisible() && i < 10; ++i)
                if (!click(canvas, next))
                    return false;
            return row->isVisible();
        };
        QVERIFY(reveal(sample));
        const auto samplePage = counter->text();
        QVERIFY(samplePage != firstPage);
        const auto sampleUnplugged = sample->grab().toImage();
        notify(46, true);
        QVERIFY(sample->isVisible());
        QCOMPARE(counter->text(), samplePage);
        QCOMPARE(title->text(), selectedSlot);
        QVERIFY(selected->isChecked());
        QVERIFY(sample->grab().toImage() != sampleUnplugged);
        notify(46, false);
        QCOMPARE(sample->grab().toImage(), sampleUnplugged);

        auto *warningRow =
                host.window()->findChild<QAbstractButton *>("headerFooterField_battery_warning");
        QVERIFY(warningRow);
        QVERIFY(reveal(warningRow));
        const auto example = warningRow->grab().toImage();
        notify(15, false);
        QCOMPARE(warning.text, strings::percentage(15));
        QVERIFY(isDimmed(example, warningRow->grab().toImage()));
        notify(19, true);
        QVERIFY(warningRow->grab().toImage() != example);
        notify(20, true);
        QVERIFY(warning.empty());
        QCOMPARE(warningRow->grab().toImage(), example);
        notify(-1, false);
        QVERIFY(warning.empty());
        QCOMPARE(warningRow->grab().toImage(), example);
    }
    QCOMPARE(host.session()->page(), startingPage);
}

void ReaderLifecycleTests::headerFooterDefaults_data()
{
    QTest::addColumn<bool>("pocketBook");
    QTest::addColumn<QString>("saved");
    QTest::addColumn<QString>("expected");
    QTest::newRow("pocketbook") << true << QString() << QString("default");
    QTest::newRow("android") << false << QString() << QString("phone");
    QTest::newRow("pocketbook-saved-phone") << true << QString("phone") << QString("phone");
    QTest::newRow("android-saved-kobalt") << false << QString("default") << QString("default");
}

// The first layout and the visible page must agree, even on a narrow PocketBook.
void ReaderLifecycleTests::headerFooterDefaults()
{
    QFETCH(bool, pocketBook);
    QFETCH(QString, saved);
    QFETCH(QString, expected);
    const auto paths = testPaths();
    if (!saved.isEmpty())
        QVERIFY(storage::writePreferences(paths.preferences(),
                                          { { headerfooter::presetKey, saved } }));
    ReaderLifecycleController controller(
            paths, testFonts, testPlaceholder,
            [pocketBook] {
                auto host = desktop::readerHostServices();
                host.display.desktopUi = false;
                host.hardware.brand = pocketBook ? ReaderBrand::PocketBook : ReaderBrand::Other;
                host.lifecycle.suspended = [] { return false; };
                host.lifecycle.clock = [] { return QStringLiteral("09:00"); };
                return host;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.closeForShutdown();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reader did not drain", __FILE__, __LINE__);
    });
    const QSize screen(824, 1648);
    QSize opening;
    controller.setOpeningResources([&](OpenRequest &request) { opening = request.size; });
    controller.open(textBook, screen);
    QTRY_VERIFY_WITH_TIMEOUT(controller.reading(), 30000);
    auto *reader = controller.window();
    reader->show();
    QVERIFY(QTest::qWaitForWindowExposed(reader));
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY(!page->image.isNull() && !reader->automation().busy());
    QCOMPARE(opening, screen - QSize(0, page->topHeight() + page->bottomHeight()));
    QCOMPARE(page->chrome, headerfooter::presetLayout(headerfooter::preset(expected)));
    const auto press = [reader](const char *name) {
        auto *button = reader->findChild<QPushButton *>(name);
        if (!button || !button->isVisible() || !button->isEnabled())
            return false;
        button->click();
        return true;
    };
    QTest::mouseClick(page, Qt::LeftButton);
    if (!saved.isEmpty()) {
        QVERIFY(press("readingMenuSettings"));
        QVERIFY(press("settingsDefaults"));
        QVERIFY(press("settingsRestoreDefaults"));
        QVERIFY(press("settingsConfirmDefaults"));
        QVERIFY(press("settingsBack"));
        QVERIFY(press("settingsClose"));
        const auto reset = pocketBook ? headerfooter::Preset::Default : headerfooter::Preset::Phone;
        QTRY_COMPARE(page->chrome, headerfooter::presetLayout(reset));
        return;
    }
    QVERIFY(press("navigationLayout"));
    QVERIFY(press("headerFooter"));
    auto *phone = reader->findChild<QPushButton *>("headerFooterPreset_phone");
    QVERIFY(phone && phone->isVisible() && phone->isEnabled());
    QCOMPARE(phone->isChecked(), expected == "phone");
    phone->click();
    QTRY_VERIFY(!page->showHeader());
}

// Checks the slot options modal, its saved flags, and their effect on the reading strip.
void ReaderLifecycleTests::headerFooterSlotOptions()
{
    using namespace headerfooter;
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            QJsonObject{ { "zen_mode", false },
                         { presetKey, "custom" },
                         { customKey, QJsonObject{ { "top_left", "title" } } } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const QSize viewport(1072, 1448);
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, viewport);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, viewport);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    const auto before = page->headerImage();
    QVERIFY(!before.isNull());
    const auto initialOptions = page->chrome.slotOptions(0);
    page->chrome.greyscale[0] = true;
    page->refreshStrips();
    const auto greyscaleOnly = page->headerImage();
    QVERIFY(greyscaleOnly != before);
    page->chrome.alignToMargin[0] = true;
    page->refreshStrips();
    QVERIFY(page->headerImage() != greyscaleOnly);
    page->chrome.setSlotOptions(0, initialOptions);
    page->refreshStrips();
    QCOMPARE(page->headerImage(), before);
    const auto press = [&](const char *name) {
        return click(canvas, reader->findChild<QWidget *>(name));
    };
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(reader->findChild<QWidget *>("navigationLayout")->isVisible());
    QVERIFY(press("navigationLayout"));
    QVERIFY(press("headerFooter"));
    QVERIFY(press("headerFooterSlot0"));
    auto *title = reader->findChild<QLabel *>("headerFooterChooserTitle");
    QVERIFY(title);
    QCOMPARE(title->text(),
             strings::get("header_footer.customize_slot")
                     .arg(strings::get("header_footer.slot.top_left")));
    QVERIFY(press("headerFooterSlotOptions"));
    auto *popup = reader->findChild<QWidget *>("headerFooterSlotOptionsPopup");
    auto *uppercase = reader->findChild<QCheckBox *>("headerFooterUppercase");
    auto *align = reader->findChild<QCheckBox *>("headerFooterAlignToMargin");
    auto *grey = reader->findChild<QCheckBox *>("headerFooterGreyscale");
    QVERIFY(popup && popup->isVisible() && uppercase && align && grey && align->isEnabled());
    QTRY_COMPARE(reader->focusWidget(), popup);
    QTest::keyClick(reader->focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!popup->isVisible());
    QVERIFY(press("headerFooterSlotOptions"));
    QVERIFY(!uppercase->isChecked() && !align->isChecked() && !grey->isChecked());
    QCOMPARE(uppercase->accessibleDescription(),
             strings::get("header_footer.uppercase_description"));
    QCOMPARE(grey->accessibleDescription(), strings::get("header_footer.greyscale_description"));
    QCOMPARE(align->accessibleDescription(),
             strings::get("header_footer.align_to_margin_description"));
    auto *preview = reader->findChild<QWidget *>("headerFooterOptionsPreview");
    auto *previewHeading = reader->findChild<QWidget *>("headerFooterOptionsPreviewHeading");
    QVERIFY(preview && previewHeading && preview->isVisible() && previewHeading->isVisible());
    QVERIFY(previewHeading->mapTo(popup, QPoint()).y() < preview->mapTo(popup, QPoint()).y());
    QVERIFY(preview->mapTo(popup, QPoint()).y() < uppercase->mapTo(popup, QPoint()).y());
    QVERIFY(uppercase->y() < grey->y() && grey->y() < align->y());
    const auto previewTitle = host.session()->title();
    QCOMPARE(preview->accessibleName(), previewTitle);
    QVERIFY(press("headerFooterUppercase"));
    QCOMPARE(preview->accessibleName(), previewTitle.toUpper());
    const auto normalPreview = preview->grab().toImage();
    QRect ink;
    for (int y = 0; y < normalPreview.height(); ++y)
        for (int x = 0; x < normalPreview.width(); ++x)
            if (qGray(normalPreview.pixel(x, y)) < 128)
                ink |= QRect(x, y, 1, 1);
    QVERIFY(!ink.isEmpty());
    QVERIFY(qAbs(ink.center().x() - normalPreview.rect().center().x()) <= 4);
    QVERIFY(qAbs(ink.center().y() - normalPreview.rect().center().y()) <= 4);
    QVERIFY(press("headerFooterGreyscale"));
    QCOMPARE(preview->accessibleName(), previewTitle.toUpper());
    QVERIFY(preview->grab().toImage() != normalPreview);
    QVERIFY(press("headerFooterOptionsCancel"));
    QVERIFY(!popup->isVisible());
    QVERIFY(!page->chrome.greyscale[0]);
    QVERIFY(press("headerFooterSlotOptions"));
    QVERIFY(!grey->isChecked());
    QCOMPARE(preview->accessibleName(), previewTitle);
    for (const auto *name :
         { "headerFooterUppercase", "headerFooterAlignToMargin", "headerFooterGreyscale" })
        QVERIFY(press(name));
    QVERIFY(press("headerFooterOptionsDone"));
    QTRY_VERIFY(page->chrome.uppercase[0] && page->chrome.alignToMargin[0]
                && page->chrome.greyscale[0]);
    QTRY_VERIFY(!reader->pendingStorageSave());
    const auto layout = storage::readJson(paths.preferences()).value(customKey).toObject();
    QCOMPARE(layout.value("uppercase").toArray().at(0).toBool(), true);
    QCOMPARE(layout.value("align_to_margin").toArray().at(0).toBool(), true);
    QCOMPARE(layout.value("greyscale").toArray().at(0).toBool(), true);
    QVERIFY(!page->chrome.greyscale[1] && !page->chrome.alignToMargin[2]);
    QVERIFY(press("headerFooterFieldsClose"));
    QVERIFY(press("headerFooterSlot1"));
    QVERIFY(press("headerFooterSlotOptions"));
    QVERIFY(!align->isEnabled());
    QVERIFY(press("headerFooterOptionsCancel"));
    QVERIFY(press("headerFooterFieldsClose"));
    QVERIFY(press("headerFooterClose"));
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(page->headerImage() != before);
    const auto firstInk = [](const QImage &image) {
        int left = image.width();
        int darkest = 255;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width() / 3; ++x) {
                const int shade = qGray(image.pixel(x, y));
                if (shade < 225)
                    left = qMin(left, x);
                darkest = qMin(darkest, shade);
            }
        return qMakePair(left, darkest);
    };
    const auto normal = firstInk(before);
    const auto styled = firstInk(page->headerImage());
    QVERIFY(styled.first > normal.first);
    QVERIFY(qAbs(styled.first - host.session()->margin()) <= 4);
    QVERIFY(styled.second > normal.second + 30 && styled.second < 225);
}

void ReaderLifecycleTests::headerFooterReplaceCustom_data()
{
    QTest::addColumn<bool>("header");
    QTest::newRow("greyscale-clock") << true;
    QTest::newRow("align-chapter-pages-left") << false;
}

// Changing just one slot option should protect Custom when editing another preset.
void ReaderLifecycleTests::headerFooterReplaceCustom()
{
    using namespace headerfooter;
    QFETCH(bool, header);
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    const auto press = [&](const char *name) {
        return click(canvas, reader->findChild<QWidget *>(name));
    };
    const auto savedCustom = [&] {
        return storage::readJson(paths.preferences()).value(customKey).toObject();
    };
    const auto standard = presetLayout(Preset::Default);
    auto custom = standard;
    if (header)
        custom.greyscale[0] = true;
    else
        custom.alignToMargin[3] = true;
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(panelVisible(reader, "navigationLayout"));
    QVERIFY(press("navigationLayout"));
    QVERIFY(press("headerFooter"));
    QVERIFY(press(header ? "headerFooterSlot0" : "headerFooterSlot3"));
    QVERIFY(press("headerFooterSlotOptions"));
    QVERIFY(press(header ? "headerFooterGreyscale" : "headerFooterAlignToMargin"));
    QVERIFY(press("headerFooterOptionsDone"));
    QVERIFY(press("headerFooterFieldsClose"));
    QCOMPARE(page->chrome, custom);
    QVERIFY(press("headerFooterPreset_default"));
    QCOMPARE(page->chrome, standard);
    QTRY_VERIFY(!reader->pendingStorageSave());
    QCOMPARE(savedCustom(), toJson(custom));

    QVERIFY(press("headerFooterSlot2"));
    QTRY_VERIFY(!reader->pendingStorageSave());
    QCOMPARE(savedCustom(), toJson(custom));
    auto *card = reader->findChild<QWidget *>("headerFooterPreset_custom");
    QVERIFY(card);
    QCOMPARE(card->accessibleName(),
             strings::get("header_footer.preset.modified_name").arg(presetLabel(Preset::Custom)));
    QVERIFY(press("keepCustomLayout"));
    QCOMPARE(page->chrome, standard);
    QTRY_VERIFY(!reader->pendingStorageSave());
    QCOMPARE(savedCustom(), toJson(custom));
    QVERIFY(press("headerFooterPreset_custom"));
    QCOMPARE(page->chrome, custom);

    QVERIFY(press("headerFooterPreset_default"));
    QVERIFY(press("headerFooterSlot2"));
    QTRY_VERIFY(panelVisible(reader, "replaceCustomLayout"));
    QVERIFY(press("replaceCustomLayout"));
    QVERIFY(press("headerFooterField_title"));
    auto replacement = standard;
    replacement.slotFields[2] = Field::BookTitle;
    QCOMPARE(page->chrome, replacement);
    QTRY_VERIFY(!reader->pendingStorageSave());
    QCOMPARE(savedCustom(), toJson(replacement));

    reader->close();
    QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    auto *next = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(next);
    QCOMPARE(next->chrome, replacement);
}

// Checks that a page turn with the menu hidden leaves the menu's controls alone, and that opening the menu brings them up to date.
void ReaderLifecycleTests::turnSkipsHiddenControls()
{
    const auto paths = testPaths();
    const auto readingFace = test::alternateReadingFace();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            QJsonObject{ { "default_font_face", readingFace },
                         { "header_footer", "custom" },
                         { "header_footer_custom",
                           QJsonObject{ { "header_size", "off" },
                                        { "top_left", "time" },
                                        { "top_right", "battery_percent_only" } } } }));
    int batteryReads = 0, percent = 73;
    int clockReads = 0;
    auto local = testLocalTime(7 * 3600000);
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [&] { return local; };
        services.lifecycle.clock = [&] {
            ++clockReads;
            return QStringLiteral("7:01 AM");
        };
        services.hardware.battery = [&] {
            ++batteryReads;
            return BatteryStatus{ percent, false, false };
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
    QTRY_VERIFY(!host.session()->busy());
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    auto *menu = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *scrubber =
            dynamic_cast<ui::PageScrubber *>(host.window()->findChild<QWidget *>("pageScrubber"));
    QVERIFY(page && menu && scrubber);
    auto *bookPosition = scrubber->findChild<QSlider *>("bookPositionIndicator");
    auto *range = scrubber->findChild<QLabel *>("scrubberRange");
    QVERIFY(bookPosition && range);
    const auto controlsPosition = [&] {
        // The chapter slider can stay on the same entry across page turns.
        return qMakePair(qMakePair(scrubber->slider()->value(), bookPosition->value()),
                         range->text());
    };
    const auto shownPosition = [&] {
        return host.session()->state().contains("book_fraction") ? bookPosition->value()
                                                                 : scrubber->slider()->value();
    };
    const auto expectedPosition = [&] {
        if (!host.session()->state().contains("book_fraction"))
            return host.session()->page();
        return host.session()->chapters().size() > 1 ? host.session()->contentsSelection().current
                                                     : host.session()->mainPercent();
    };
    // Opening syncs the controls once, hidden.
    QCoreApplication::processEvents();
    auto *marks = dynamic_cast<BookmarkList *>(host.window()->findChild<QWidget *>("bookmarkList"));
    QVERIFY(marks && !marks->isVisible());
    QCOMPARE(host.session()->fontFace(), readingFace);
    const QString hiddenFace = QStringLiteral("IBM Plex Mono");
    marks->setExcerptFont(hiddenFace);
    batteryReads = 0;
    clockReads = 0;
    local = local.addSecs(60);
    const auto start = host.session()->state().value("position");
    const auto shown = controlsPosition();
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && host.session()->state().value("position") != start);
    // The refresh after the painted turn runs from the event loop.
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    // Hybrid can publish a second update for the same frame as the
    // background page estimates arrive. It must leave the menu untouched.
    host.session()->updated();
    QCOMPARE(controlsPosition(), shown);
    QCOMPARE(marks->excerptFont().family(), hiddenFace);
    QVERIFY(!menu->isVisible());
    QCOMPARE(batteryReads, 0);
    QCOMPARE(clockReads, 0);
    percent = 64;
    // The menu opens with the page that is shown now.
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(menu->isVisible());
    QTRY_COMPARE(shownPosition(), expectedPosition());
    QVERIFY(controlsPosition() != shown);
    const auto *indicator = dynamic_cast<ui::BatteryIndicator *>(
            host.window()->findChild<QWidget *>("menuBattery"));
    QVERIFY(indicator && indicator->isVisible());
    QCOMPARE(indicator->level(), percent);
    const auto *menuClock = host.window()->findChild<QLabel *>("menuClock");
    QVERIFY(menuClock && menuClock->isVisible());
    QCOMPARE(menuClock->text(), QStringLiteral("7:01 AM"));
    QCOMPARE(clockReads, 1);
    QCOMPARE(marks->excerptFont().family(), hiddenFace);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuBookmarks")));
    QTRY_VERIFY(marks->isVisible());
    QCOMPARE(marks->excerptFont().family(), readingFace);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("bookmarkListClose")));
    QTRY_VERIFY(!marks->isVisible());
    QVERIFY(menu->isVisible());
    const auto firstTurn = host.session()->state().value("position");
    const auto open = controlsPosition();
    // With the menu open, a page button turn updates the controls at once.
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && host.session()->state().value("position") != firstTurn);
    QTRY_COMPARE(shownPosition(), expectedPosition());
    QVERIFY(controlsPosition() != open);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationLayout")));
    QVERIFY(click(canvas, host.window()->findChild<QWidget *>("headerFooter")));
    const auto *headerSlot = host.window()->findChild<QPushButton *>("headerFooterSlot2");
    const auto *timeSlot = host.window()->findChild<QPushButton *>("headerFooterSlot0");
    QVERIFY(headerSlot && !headerSlot->isVisible());
    QVERIFY(timeSlot && !timeSlot->isVisible());
    auto *footerSlot = host.window()->findChild<QPushButton *>("headerFooterSlot3");
    QVERIFY(click(canvas, footerSlot));
    auto *chooser = host.window()->findChild<QWidget *>("headerFooterChooser");
    QTRY_VERIFY(chooser && chooser->isVisible());
    QCOMPARE(clockReads, 1);
}
