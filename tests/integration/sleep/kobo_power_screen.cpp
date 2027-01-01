#include "hosts/kobo/common/home_sleep_screen.h"
#include "hosts/kobo/display/sleep_refresh.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/reader_environment.h"
#include "support/font_fixtures.h"
#include "hosts/kobo/common/window_presentation.h"
#include "app/reader/sleep/sleep_screen.h"
#include "render/image_damage.h"
#include "render/sleep_paint.h"
#include "ui/style/fonts.h"
#include "assets/assets.h"
#include "storage/sleep_snapshot.h"
#include "support/percentage_text.h"
#include <QDir>
#include <QFile>
#include <QApplication>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QPointer>
#include <QPainter>
#include <QPaintEvent>
#include <QGraphicsProxyWidget>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QLabel>
#include <QTest>
#include <QScreen>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThread>
#include <atomic>
#include <array>
#include <algorithm>
#include "support/main_thread.h"
#include <qpa/qwindowsysteminterface.h>

// These substitute the native battery service and window types only. The
// overlay, composition and power-screen owner are the production Kobo code.
namespace kobalt {
namespace nickel {
QVariantMap selectedPowerBook;

QVariantMap nativePowerBook()
{
    return selectedPowerBook;
}
} // namespace nickel

bool nativeReaderSleepScreenAvailable()
{
    return true;
}

NativeBatteryStatus battery{ 67, true, false };
std::function<void()> batteryChanged;

NativeBatteryStatus nativeReaderBattery()
{
    return battery;
}

void observeNativeBattery(QObject *context, std::function<void()> changed)
{
    QPointer<QObject> guard(context);
    batteryChanged = [guard, changed] {
        if (guard)
            changed();
    };
}
} // namespace kobalt

class Device
{
public:
    static Device *getCurrentDevice();
    bool isSpaKobo() const;
    bool claraColour = false;
};

Device *Device::getCurrentDevice()
{
    static Device device;
    return &device;
}

bool Device::isSpaKobo() const
{
    return claraColour;
}

class MainWindowView : public QWidget
{
    Q_OBJECT
};

class ReadingView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class AbstractPowerView : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class PaintCounter : public QObject
{
public:
    int count = 0;
    QRegion damage;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) {
            ++count;
            damage += static_cast<QPaintEvent *>(event)->region();
        }
        return false;
    }
};

class PaintProbe : public QWidget
{
public:
    explicit PaintProbe(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    int paints = 0;
    int deferredUpdates = 0;
    bool repaintAgain = false;
    QColor color = Qt::white;
    QColor painted;

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::UpdateLater)
            ++deferredUpdates;
        return QWidget::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        ++paints;
        painted = color;
        QPainter(this).fillRect(rect(), color);
        if (repaintAgain) {
            repaintAgain = false;
            color = Qt::gray;
            update();
        }
    }
};

// Checks the Kobo sleep and power-off frames: saved and prepared backdrops, battery status, invalidation by a later book and handoff repaints.
class PowerScreenTests : public QObject
{
    Q_OBJECT

    static void turn(Qt::ScreenOrientation orientation)
    {
        QWindowSystemInterface::handleScreenOrientationChange(QGuiApplication::primaryScreen(),
                                                              orientation);
        QWindowSystemInterface::flushWindowSystemEvents();
    }

private slots:

    void batteryFollowsNickelViews()
    {
        using State = kobalt::nickel::BatteryTracker::State;
        MainWindowView window;
        QWidget home(&window);
        home.setObjectName("HomePageView");
        window.show();
        QTemporaryDir directory;
        kobalt::nickel::HomeSleepScreen screen({ directory.path() }, nullptr);
        int changes = 0;
        screen.observeActivity([&] { ++changes; });
        QVERIFY(screen.activity() == State::Home);
        ReadingView reader(&window);
        reader.show();
        QVERIFY(screen.activity() == State::BuiltIn);
        home.hide();
        QWidget controls(&reader);
        controls.show();
        QCOMPARE(changes, 1);
        reader.hide();
        QVERIFY(screen.activity() == State::Other);
        QWidget store(&window);
        store.setObjectName("WebStoreView");
        store.show();
        QVERIFY(screen.activity() == State::Store);
        store.hide();
        home.show();
        QVERIFY(screen.activity() == State::Home);
        QCOMPARE(changes, 5);
    }

    // Home gets the saved mode before a book opens. A stale USB result
    // must not change the mode after a newer profile has arrived.
    void systemGrayscaleFollowsCurrentProfile()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        QList<bool> changes;
        kobalt::nickel::ReaderEnvironment environment(root.path());
        environment.paths.directory = root.path();
        environment.setSystemGrayscale = [&](bool on) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            changes.append(on);
        };
        const auto settings = environment.paths.preferences();
        QVERIFY(kobalt::storage::writeJson(settings,
                                           { { "schema", 1 },
                                             { "system_grayscale", true },
                                             { "system_grayscale_confirmed", true } }));
        environment.verifyAssets(this, "boot");
        QTRY_COMPARE(changes, QList<bool>{ true });
        QVERIFY(environment.grayscaleConfirmed);
        environment.verifyAssets(this, "usb");
        QSemaphore done;
        kobalt::qt::invoke(kobalt::engineWorker(), [&] { done.release(); }, Qt::QueuedConnection);
        done.acquire();
        QVERIFY(kobalt::storage::writeJson(settings,
                                           { { "schema", 1 }, { "system_grayscale", "true" } }));
        environment.verifyAssets(this, "usb");
        QTRY_COMPARE(changes, QList<bool>({ true, false }));
        QVERIFY(!environment.grayscaleConfirmed);
    }

    void manageKobaltSavesOnlyGrayscale()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        std::atomic<quint64> permit{ 1 };
        QList<bool> changes, results;
        kobalt::nickel::ReaderEnvironment environment(root.path());
        environment.paths.directory = root.path();
        const auto settings = environment.paths.preferences();
        QVERIFY(kobalt::storage::writeJson(settings, { { "schema", 1 }, { "dark_mode", true } }));
        environment.setSystemGrayscale = [&](bool on) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            changes.append(on);
        };
        environment.verifyAssets(this, "boot", {}, [&] { return permit.load(); });
        QTRY_COMPARE(changes, QList<bool>{ false });
        const auto done = [&](bool ok) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            results.append(ok);
        };
        environment.saveSystemGrayscale(true, done);
        QTRY_COMPARE(results, QList<bool>{ true });
        QCOMPARE(changes, QList<bool>({ false, true }));
        const auto saved = kobalt::storage::readPreferencesOnly(settings).object;
        QVERIFY(saved.value("system_grayscale").toBool());
        QVERIFY(saved.value("system_grayscale_confirmed").toBool());
        QVERIFY(environment.grayscaleConfirmed);
        QVERIFY(saved.value("dark_mode").toBool());

        QVERIFY(kobalt::storage::writeJson(settings, { { "schema", 99 } }));
        environment.saveSystemGrayscale(false, done);
        QTRY_COMPARE(results, QList<bool>({ true, false }));
        QCOMPARE(kobalt::storage::readJson(settings).value("schema").toInt(), 99);
        QCOMPARE(changes.size(), 2);

        QVERIFY(kobalt::storage::writeJson(settings, saved));
        environment.saveSystemGrayscale(false, done);
        permit.store(0);
        QTRY_COMPARE(results, QList<bool>({ true, false, false }));
        QCOMPARE(changes.size(), 2);
    }

    void bootFontsSurviveEarlyOpeningAndRemount()
    {
        kobalt::nickel::ReaderEnvironment environment(QStringLiteral(KOBALT_TEST_ASSET_ROOT));
        QList<bool> verified;
        const auto finish = [&](bool valid) { verified.append(valid); };
        environment.verifyAssets(this, "boot", finish);
        QSemaphore prepared;
        kobalt::qt::invoke(
                kobalt::engineWorker(), [&] { prepared.release(); }, Qt::QueuedConnection);
        prepared.acquire();
        QVERIFY(!environment.canPrepareSpeculatively());
        // A foreground request before queued delivery owns the directory.
        const auto directory = environment.fonts().contentAddressedFontDirectory;
        QVERIFY(!directory.isEmpty());
        QTRY_COMPARE(verified, QList<bool>{ true });
        QVERIFY(environment.canPrepareSpeculatively());
        QCOMPARE(environment.fonts().contentAddressedFontDirectory, directory);
        environment.verifyAssets(this, "usb", finish);
        QTRY_COMPARE(verified, QList<bool>({ true, true }));
        QCOMPARE(environment.fonts().contentAddressedFontDirectory, directory);
    }

    void bootFontsDoNotRestartCancelledPreparation()
    {
        kobalt::nickel::ReaderEnvironment environment(QStringLiteral(KOBALT_TEST_ASSET_ROOT));
        bool verified = false;
        environment.verifyAssets(this, "boot", [&](bool valid) { verified = valid; });
        // Nickel takes the book before the worker's queued completion runs.
        environment.cancelStartupPreparation();
        QTRY_VERIFY(verified);
        QVERIFY(!environment.canPrepareSpeculatively());
        QVERIFY(!environment.fonts().contentAddressedFontDirectory.isEmpty());
    }

    void openingFontsDeliverOnlyToCurrentRequest()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        kobalt::nickel::ReaderEnvironment environment(root.path());
        QStringList called;
        environment.verifyAssets(this, "boot", [&](bool) { called.append("stale startup"); });
        environment.whenOpeningFontsReady([&] { called.append("stale opening"); });

        // Both verification and preparation finish on the worker. Hold its
        // queued GUI delivery until a new USB generation replaces it.
        QSemaphore prepared;
        kobalt::qt::invoke(
                kobalt::engineWorker(), [&] { prepared.release(); }, Qt::QueuedConnection);
        prepared.acquire();
        QVERIFY(environment.assets.available());
        QVERIFY(called.isEmpty());
        environment.verifyAssets(
                this, "usb", [&](bool valid) { called.append(valid ? "verified" : "invalid"); });
        environment.whenOpeningFontsReady([&] { called.append("replaced"); });
        environment.whenOpeningFontsReady([&] { called.append("current"); });
        QVERIFY(called.isEmpty());
        QTRY_COMPARE(called.size(), 2);
        QCOMPARE(called.count("verified"), 1);
        QCOMPARE(called.count("current"), 1);
        environment.whenOpeningFontsReady([&] { called.append("ready"); });
        QCOMPARE(called.last(), QStringLiteral("ready"));

        environment.verifyAssets(
                this, "usb", [&](bool valid) { called.append(valid ? "finished" : "invalid"); });
        environment.whenOpeningFontsReady([&] { called.append("cancelled"); });
        environment.cancelOpeningFontWait();
        QTRY_COMPARE(called.last(), QStringLiteral("finished"));
        QCOMPARE(called.count("cancelled"), 0);
    }

    void openingRechecksFontsAfterFailedRead()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        kobalt::nickel::ReaderEnvironment environment(root.path());
        QList<bool> verified;
        environment.verifyAssets(this, "startup", [&](bool valid) { verified.append(valid); });
        QTRY_COMPARE(verified.size(), 1);
        QVERIFY(verified.first());
        QVERIFY(kobalt::ui::openingFontsPrepared(environment.assets));
        // The worker verified the bundle, then could not read its fonts.
        kobalt::ui::setPreparedOpeningFonts(environment.assets, {});
        QVERIFY(environment.assetsAvailable());
        QVERIFY(!kobalt::ui::openingFontsPrepared(environment.assets));
        // The opening waits for a new read on the worker instead of failing.
        bool resumed = false;
        environment.whenOpeningFontsReady([&] { resumed = true; });
        QVERIFY(!resumed);
        QTRY_VERIFY(resumed);
        QVERIFY(environment.assetsAvailable());
        QVERIFY(kobalt::ui::openingFontsPrepared(environment.assets));
        QCOMPARE(verified.size(), 1);
    }

    void homeFontsRereadAfterFailedRead()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        kobalt::nickel::ReaderEnvironment environment(root.path());
        QList<bool> verified;
        environment.verifyAssets(this, "startup", [&](bool valid) { verified.append(valid); });
        QTRY_COMPARE(verified.size(), 1);
        QVERIFY(verified.first());
        // The worker verified the bundle, then could not read its fonts.
        kobalt::ui::setPreparedOpeningFonts(environment.assets, {});
        // The Home sleep screen waits for a new read instead of drawing without them.
        QList<bool> delivered;
        QVERIFY(environment.deferHomeFonts([&](bool prepared) { delivered.append(prepared); }));
        QTRY_COMPARE(delivered.size(), 1);
        QVERIFY(delivered.first());
        QVERIFY(kobalt::ui::openingFontsPrepared(environment.assets));
        QCOMPARE(verified.size(), 1);
        // Prepared fonts need no wait.
        QVERIFY(!environment.deferHomeFonts([&](bool prepared) { delivered.append(prepared); }));
    }

    void openingFontReadSeesStorageChange_data()
    {
        QTest::addColumn<quint64>("nextPermit");
        QTest::newRow("exported") << quint64(0);
        QTest::newRow("remounted") << quint64(2);
    }

    void openingFontReadSeesStorageChange()
    {
        QFETCH(quint64, nextPermit);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        kobalt::nickel::ReaderEnvironment environment(root.path());
        std::atomic<quint64> permit{ 1 };
        QList<bool> verified;
        environment.verifyAssets(
                this, "startup", [&](bool valid) { verified.append(valid); },
                [&] { return permit.load(); });
        QTRY_COMPARE(verified.size(), 1);
        QVERIFY(verified.first());
        kobalt::ui::setPreparedOpeningFonts(environment.assets, {});
        int resumed = 0;
        environment.whenOpeningFontsReady([&] { ++resumed; });
        QSemaphore read;
        kobalt::qt::invoke(kobalt::engineWorker(), [&] { read.release(); }, Qt::QueuedConnection);
        read.acquire();
        // Nickel took storage after the read but before its queued GUI delivery.
        permit.store(nextPermit);
        const bool mounted = nextPermit != 0;
        if (mounted) {
            // Remounted files are checked again before the opening resumes.
            QTRY_COMPARE(resumed, 1);
            QVERIFY(environment.assetsAvailable());
            QVERIFY(kobalt::ui::openingFontsPrepared(environment.assets));
        } else {
            QTRY_VERIFY(!environment.assetsAvailable());
            QCoreApplication::processEvents();
            QCOMPARE(resumed, 0);
        }
        QCOMPARE(verified.size(), 1);
    }

    void homeSleepReceivesPreparedFonts_data()
    {
        QTest::addColumn<bool>("shown");
        QTest::addColumn<bool>("dismissed");
        QTest::addColumn<bool>("powerOff");
        QTest::newRow("before-power-view") << false << false << false;
        QTest::newRow("after-power-view") << true << false << false;
        QTest::newRow("after-wake") << true << true << false;
        QTest::newRow("power-off") << true << false << true;
    }

    void homeSleepReceivesPreparedFonts()
    {
        QFETCH(bool, shown);
        QFETCH(bool, dismissed);
        QFETCH(bool, powerOff);
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Card);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(storage::writeBookState(paths, "private",
                                        { { "book", "private" },
                                          { "hide_book_on_sleep_screen", true },
                                          { "percent", 43 } }));
        // Other rows of this executable already loaded the bundled faces.
        // Use a different detail face to make the initially drawn text observable.
        const auto normalFace = ui::interfaceFont().family();
        const auto restoreFace = qScopeGuard([&] { ui::setInterfaceFontFamily(normalFace); });
        ui::setInterfaceFontFamily(QStringLiteral("Instrument Serif"));

        MainWindowView window;
        window.resize(QGuiApplication::primaryScreen()->size());
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        nickel::HomeSleepScreen owner(paths, nullptr);
        nickel::selectedPowerBook = { { "ContentID", "private" } };
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("private"));
        nickel::ReaderEnvironment environment(QStringLiteral(KOBALT_TEST_ASSET_ROOT));
        bool delivered = false, registered = false;
        owner.setFontSource(environment, [&] {
            registered = ui::initializeInterfaceFonts(environment.assets);
            ui::setInterfaceFontFamily(normalFace);
            return registered;
        });
        // Sleep can arrive before verification, or while its result is queued on the GUI.
        QSemaphore startVerification;
        if (!shown)
            qt::invoke(engineWorker(), [&] { startVerification.acquire(); }, Qt::QueuedConnection);
        environment.verifyAssets(this, "boot", [&](bool valid) { delivered = valid; });
        if (shown) {
            QSemaphore verified;
            qt::invoke(engineWorker(), [&] { verified.release(); }, Qt::QueuedConnection);
            verified.acquire();
        }
        bool resumedOpening = false;
        environment.whenOpeningFontsReady([&] { resumedOpening = true; });
        const bool wasVerified = environment.assets.available();
        const bool prepared = owner.prepareHomeScreen(powerOff, "private");
        if (!shown)
            startVerification.release();
        QCOMPARE(wasVerified, shown);
        QVERIFY(prepared);
        QVERIFY(owner.waitingForFonts());
        const auto frame = [&] { return power.findChild<QWidget *>("sleepFrame"); };
        QImage initial;
        QPointer<QWidget> original;
        if (shown) {
            owner.present();
            original = frame();
            QVERIFY(original);
            initial = frame()->grab().toImage().convertToFormat(QImage::Format_RGB32);
        }
        QVERIFY(!delivered);
        if (dismissed)
            owner.clear();
        // A new battery reading makes the second composition distinguishable
        // even when another test has already registered the same font faces.
        battery = { 31, false, false };
        environment.cancelOpeningFontWait();
        QTRY_VERIFY(delivered);
        QCOMPARE(registered, !dismissed);
        QVERIFY(!resumedOpening);
        QVERIFY(!owner.waitingForFonts());
        if (!shown || dismissed) {
            QVERIFY(!frame());
            owner.present();
        } else {
            QVERIFY(original && original == frame());
        }
        if (dismissed) {
            QVERIFY(!frame());
            return;
        }
        QVERIFY(frame());
        sleep::Snapshot progress;
        progress.percent = 43;
        progress.progress = strings::get("sleep.percent_read").arg(strings::percentArgument(43));
        const auto neutral =
                sleep::privateSnapshot(window.size(), preferences, progress, false, powerOff);
        const auto expected = reader::sleepDesignImage(neutral.image, neutral, 31,
                                                       powerOff ? reader::SleepStatus::PoweredOff
                                                                : reader::SleepStatus::Sleeping);
        if (shown)
            QVERIFY(initial != expected);
        QCOMPARE(frame()->grab().toImage().convertToFormat(QImage::Format_RGB32), expected);
    }

    void stockStorageChangesBeforeFontDelivery_data()
    {
        QTest::addColumn<quint64>("nextPermit");
        QTest::newRow("exported") << quint64(0);
        QTest::newRow("remounted") << quint64(2);
    }

    void stockStorageChangesBeforeFontDelivery()
    {
        QFETCH(quint64, nextPermit);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!kobalt::test::copyOpeningFontFixture(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                                                      root.path())
                         .isEmpty());
        kobalt::nickel::ReaderEnvironment environment(root.path());
        std::atomic<quint64> permit{ 1 };
        int resumed = 0;
        QList<bool> verified;
        environment.verifyAssets(
                this, "startup", [&](bool valid) { verified.append(valid); },
                [&] { return permit.load(); });
        environment.whenOpeningFontsReady([&] { ++resumed; });
        QSemaphore prepared;
        kobalt::qt::invoke(
                kobalt::engineWorker(), [&] { prepared.release(); }, Qt::QueuedConnection);
        prepared.acquire();
        // Nickel took storage after verification but before queued GUI delivery.
        permit.store(nextPermit);
        QTRY_COMPARE(verified.size(), 1);
        const bool mounted = nextPermit != 0;
        QCOMPARE(verified.first(), mounted);
        QCOMPARE(environment.assets.available(), mounted);
        QCOMPARE(resumed, int(mounted));
    }

    // Compare actual native-frame pixels before and after Nickel changes orientation.
    void sleepImageHandoffKeepsReadingDirection_data()
    {
        QTest::addColumn<int>("reading");
        QTest::addColumn<int>("native");
        QTest::addColumn<bool>("followReading");
        QTest::addColumn<bool>("claraColour");
        for (auto reading : { Qt::PortraitOrientation, Qt::InvertedPortraitOrientation,
                              Qt::LandscapeOrientation, Qt::InvertedLandscapeOrientation }) {
            for (auto native : { Qt::PortraitOrientation, Qt::InvertedPortraitOrientation,
                                 Qt::LandscapeOrientation, Qt::InvertedLandscapeOrientation }) {
                for (bool followReading : { false, true }) {
                    for (bool claraColour : { false, true })
                        QTest::newRow(qPrintable(QString("%1-to-%2-follow-%3-%4")
                                                         .arg(int(reading))
                                                         .arg(int(native))
                                                         .arg(followReading)
                                                         .arg(claraColour ? "clara" : "standard")))
                                << int(reading) << int(native) << followReading << claraColour;
                }
            }
        }
    }

    void sleepImageHandoffKeepsReadingDirection()
    {
        QFETCH(int, reading);
        QFETCH(int, native);
        QFETCH(bool, followReading);
        QFETCH(bool, claraColour);
        auto *device = Device::getCurrentDevice();
        device->claraColour = claraColour;
        const auto resetDevice = qScopeGuard([device] { device->claraColour = false; });
        auto *screen = QGuiApplication::primaryScreen();
        const auto original = screen->orientation();
        const auto restore = qScopeGuard([&] { turn(original); });
        turn(Qt::ScreenOrientation(reading));
        QCOMPARE(screen->orientation(), Qt::ScreenOrientation(reading));

        kobalt::sleep::Snapshot shot;
        shot.orientation = screen->orientation();
        shot.mode = kobalt::sleep::Mode::Cover;
        const bool landscape =
                reading == Qt::LandscapeOrientation || reading == Qt::InvertedLandscapeOrientation;
        shot.image = QImage(landscape ? QSize(120, 80) : QSize(80, 120), QImage::Format_RGB32);
        shot.image.fill(Qt::white);
        {
            QPainter painter(&shot.image);
            painter.fillRect(0, 0, 20, 30, Qt::red);
            painter.fillRect(40, 50, 30, 20, Qt::blue);
        }
        const auto expectedBackdrop = landscape && !followReading
                ? kobalt::sleep::coverBackground(shot.image, QSize(80, 120))
                : shot.image;
        if (!followReading)
            kobalt::reader::portraitSleepSnapshot(shot);

        MainWindowView window;
        AbstractPowerView power(&window);
        window.show();
        power.show();
        auto presentation = kobalt::nickel::makeWindowPresentation(nullptr, true);
        // SleepFrame must keep the capture's direction even if Nickel restores
        // a different orientation after the reader hides.
        for (int shown : { reading, native }) {
            turn(Qt::ScreenOrientation(shown));
            const bool sideways =
                    shown == Qt::LandscapeOrientation || shown == Qt::InvertedLandscapeOrientation;
            window.resize(sideways ? QSize(120, 80) : QSize(80, 120));
            power.setGeometry(window.rect());
            if (shown == reading)
                QVERIFY(presentation->presentSleepScreen(shot.image, shot.orientation));
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(frame);
            const auto expectedOrientation = followReading       ? Qt::ScreenOrientation(reading)
                    : reading == Qt::InvertedPortraitOrientation ? Qt::InvertedPortraitOrientation
                                                                 : Qt::PortraitOrientation;
            // In successive clockwise turns, the portrait bottom bezel moves
            // from bottom to left, top, then right. Clara's Landscape has its
            // bezel on the left; a standard panel has it on the right.
            const QList<Qt::ScreenOrientation> clockwise = {
                Qt::PortraitOrientation,
                claraColour ? Qt::LandscapeOrientation : Qt::InvertedLandscapeOrientation,
                Qt::InvertedPortraitOrientation,
                claraColour ? Qt::InvertedLandscapeOrientation : Qt::LandscapeOrientation
            };
            QTransform transform;
            transform.rotate(90
                             * (clockwise.indexOf(Qt::ScreenOrientation(shown))
                                - clockwise.indexOf(expectedOrientation)));
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expectedBackdrop.transformed(transform));
        }
    }

    void privateLastBookIgnoresCachedImagesAndGlobalDesign_data()
    {
        QTest::addColumn<bool>("nativeCover");
        QTest::newRow("saved-page") << false;
        QTest::newRow("native-cover-reference") << true;
    }

    void privateLastBookIgnoresCachedImagesAndGlobalDesign()
    {
        QFETCH(bool, nativeCover);
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        {
            kobalt::nickel::selectedPowerBook = { { "ContentID", "private" },
                                                  { "DateLastRead", "2026-10-24T09:00:00Z" } };
            QVERIFY(storage::writeBookState(
                    paths, "private",
                    { { "book", "private" }, { "hide_book_on_sleep_screen", true } }));
            MainWindowView window;
            window.resize(QGuiApplication::primaryScreen()->size());
            AbstractPowerView power(&window);
            power.setGeometry(window.rect());
            window.show();
            power.show();
            // Even a valid old cover reference or a saved page must be ignored.
            sleep::Snapshot stale;
            stale.image = QImage(window.size(), QImage::Format_RGB32);
            stale.image.fill(Qt::red);
            stale.mode = sleep::Mode::Page;
            stale.details.title = "Private title";
            if (nativeCover) {
                const auto path = directory.path() + "/native-cover.png";
                QVERIFY(stale.image.save(path));
                const QFileInfo file(path);
                stale.mode = sleep::Mode::Cover;
                stale.dimPage = false;
                stale.coverPath = path;
                stale.coverBytes = file.size();
                stale.coverModified = file.lastModified().toMSecsSinceEpoch();
            }
            nickel::HomeSleepScreen owner(paths, nullptr);
            owner.remember(stale, "private");
            owner.finishSave();
            for (const auto design : sleep::designs) {
                QJsonObject preferences;
                sleep::setDesign(preferences, design);
                QVERIFY(storage::writePreferences(paths.preferences(), preferences));
                for (bool off : { false, true }) {
                    owner.prepare(true, off);
                    owner.present();
                    auto *frame = power.findChild<QWidget *>("sleepFrame");
                    QVERIFY(frame);
                    const auto neutral = sleep::privateSnapshot(window.size(), preferences);
                    const auto expected = reader::sleepDesignImage(
                            neutral.image, neutral, 67,
                            off ? reader::SleepStatus::PoweredOff : reader::SleepStatus::Charging);
                    QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                             expected);
                    owner.clear();
                }
            }
            // Revocation forgets the snapshot. Nickel can still select this
            // private book while its failed local save waits for Retry.
            QJsonObject preferences;
            sleep::setDesign(preferences, sleep::Design::Stock);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
            owner.refreshBook();
            QTRY_VERIFY(owner.bookReady("private"));
            owner.forget();
            owner.pauseBookUpdates(true);
            QVERIFY(owner.prepareHomeScreen(false, "private"));
            owner.present();
            auto *hidden = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(hidden);
            const auto neutral = sleep::privateSnapshot(window.size(), preferences);
            QCOMPARE(hidden->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     reader::sleepDesignImage(neutral.image, neutral, 67,
                                              reader::SleepStatus::Charging));
            owner.clear();
            owner.pauseBookUpdates(false);
            // A verified private snapshot retains anonymous statistics after restart.
            sleep::setDesign(preferences, sleep::Design::Ring);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
            sleep::Snapshot progress;
            progress.percent = 42;
            progress.progress = "42% read";
            progress.details.title = "Private title";
            const auto privateShot = sleep::privateSnapshot(window.size(), preferences, progress);
            owner.remember(privateShot, "private");
            owner.finishSave();
            {
                nickel::HomeSleepScreen restored(paths, nullptr);
                QVERIFY(restored.preparePrivateScreen());
                restored.present();
                auto *frame = power.findChild<QWidget *>("sleepFrame");
                QVERIFY(frame);
                QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                         reader::sleepDesignImage(privateShot.image, privateShot, 67,
                                                  reader::SleepStatus::Charging));
            }
            // Finished status is independent of the raw page percentage.
            QVERIFY(storage::writeBookState(paths, "private",
                                            { { "book", "private" },
                                              { "hide_book_on_sleep_screen", true },
                                              { "percent", 94 },
                                              { "position", "/body/p[7]" },
                                              { "finished_position", "/body/p[7]" } }));
            sleep::setDesign(preferences, sleep::Design::Letter);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
            progress.percent = 100;
            progress.progress =
                    strings::get("sleep.percent_read").arg(strings::percentArgument(100));
            const auto completed = sleep::privateSnapshot(window.size(), preferences, progress);
            owner.remember(completed, "private");
            owner.finishSave();
            for (bool off : { false, true }) {
                nickel::HomeSleepScreen restored(paths, nullptr);
                QVERIFY(restored.preparePrivateScreen(off));
                restored.present();
                auto *frame = power.findChild<QWidget *>("sleepFrame");
                QVERIFY(frame);
                QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                         reader::sleepDesignImage(completed.image, completed, 67,
                                                  off ? reader::SleepStatus::PoweredOff
                                                      : reader::SleepStatus::Charging));
            }
            // A restart needs no retained image, and opening another book does not inherit privacy.
            owner.forget();
            nickel::HomeSleepScreen restarted(paths, nullptr);
            QVERIFY(restarted.preparePrivateScreen());
            restarted.present();
            QVERIFY(power.findChild<QWidget *>("sleepFrame"));
            restarted.clear();
            kobalt::nickel::selectedPowerBook = { { "ContentID", "public" },
                                                  { "DateLastRead", "2026-10-24T09:00:01Z" } };
            QVERIFY(!restarted.preparePrivateScreen());
            restarted.present();
            QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
            // During opening, Nickel may not have committed this book's last-read stamp yet.
            QVERIFY(restarted.preparePrivateScreen(false, "private"));
            restarted.present();
            QVERIFY(power.findChild<QWidget *>("sleepFrame"));
            restarted.clear();
            nickel::selectedPowerBook = { { "ContentID", "private" },
                                          { "DateLastRead", "2026-10-24T09:00:02Z" } };
            QVERIFY(restarted.preparePrivateScreen(true));
            restarted.clear();
            // An unavailable native selection cannot restore a saved cover.
            nickel::selectedPowerBook.clear();
            QVERIFY(restarted.preparePrivateScreen(true));
        }
    }

    // Outside the reader, the last book Kobalt opened gets Kobalt's screen,
    // drawn from current data with no saved image.
    void homeScreenDrawsLastKobaltBook()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QJsonObject positions;
        positions[sleep::value(sleep::Design::Seal)] = sleep::value(sleep::Place::TopLeft);
        QVERIFY(storage::writeBookState(paths, "kobalt-book",
                                        { { "book", "kobalt-book" },
                                          { "percent", 40 },
                                          { "sleep_positions", positions } }));
        MainWindowView window;
        window.resize(QGuiApplication::primaryScreen()->size());
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        nickel::HomeSleepScreen owner(paths, nullptr);
        const auto choose = [&](sleep::Design design) {
            QJsonObject preferences;
            sleep::setDesign(preferences, design);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        };
        nickel::selectedPowerBook = { { "ContentID", "kobalt-book" },
                                      { "Title", "Type Tester" },
                                      { "Attribution", "N. Farbridge" },
                                      { "ReadStatus", 1 },
                                      { "___PercentRead", 42 } };
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("kobalt-book"));
        // Kobo's own screen stays Nickel's.
        choose(sleep::Design::Stock);
        QVERIFY(!owner.prepareHomeScreen());
        // The seal sits where this book put it. Without a cached cover, the
        // status stays on blank paper.
        choose(sleep::Design::Seal);
        QVERIFY(owner.prepareHomeScreen());
        owner.present();
        auto *frame = power.findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        QSize size = window.size();
        size = QSize(qMin(size.width(), size.height()), qMax(size.width(), size.height()));
        sleep::Snapshot expected;
        expected.image = QImage(size, QImage::Format_RGB32);
        expected.image.fill(Qt::white);
        expected.orientation = Qt::PortraitOrientation;
        expected.mode = sleep::Mode::Plain;
        expected.design = sleep::Design::Seal;
        expected.tile = sleep::Tile::None;
        expected.place = sleep::Place::TopLeft;
        expected.dimPage = false;
        expected.percent = 42;
        expected.progress = strings::get("sleep.percent_read").arg(strings::percentArgument(42));
        expected.details.title = "Type Tester";
        expected.details.author = "N. Farbridge";
        QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                 reader::sleepDesignImage(expected.image, expected, 67,
                                          reader::SleepStatus::Charging));
        owner.clear();
        // Reading page dims what Nickel shows and keeps its bookmark over it.
        choose(sleep::Design::Page);
        QVERIFY(owner.prepareHomeScreen(true));
        owner.present();
        frame = power.findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        QVERIFY(frame->grab().toImage()
                != reader::sleepDesignImage(expected.image, expected, 67,
                                            reader::SleepStatus::PoweredOff));
        owner.clear();
        // A page-based power-off design must use the original Home screen even
        // when a different sleep design and Nickel's sleep view cover it.
        power.hide();
        sleep::Custom custom;
        custom.same = false;
        custom.sleep = { sleep::Mode::Plain, sleep::Design::Seal, {} };
        custom.off = { sleep::Mode::Page, sleep::Design::Pill, {} };
        QJsonObject preferences;
        sleep::setCustom(preferences, custom);
        sleep::setDesign(preferences, sleep::Design::Custom);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(owner.prepareHomeScreen(true));
        power.show();
        const auto pixels = [&] {
            auto *shown = power.findChild<QWidget *>("sleepFrame");
            return shown ? shown->grab().toImage() : QImage();
        };
        const auto direct = pixels();
        QVERIFY(!direct.isNull());
        owner.clear();
        power.hide();
        QVERIFY(owner.prepareHomeScreen());
        power.setStyleSheet("background-color: red");
        power.show();
        owner.present();
        QVERIFY(!pixels().isNull() && pixels() != direct);
        QVERIFY(owner.prepareHomeScreen(true));
        owner.present();
        QCOMPARE(pixels(), direct);
        power.hide();
        power.show();
        QCOMPARE(pixels(), direct);
        owner.clear();
        // Nickel may show its power view before reporting that sleep started.
        // Its artwork must not become the reading-page backdrop at shutdown.
        QVERIFY(owner.prepareHomeScreen());
        owner.present();
        QVERIFY(owner.prepareHomeScreen(true));
        owner.present();
        const auto viewFirst = pixels();
        QVERIFY(!viewFirst.isNull());
        owner.clear();
        custom.off.backdrop = sleep::Mode::Plain; // No cover in this fixture.
        sleep::setCustom(preferences, custom);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(owner.prepareHomeScreen(true));
        owner.present();
        QCOMPARE(viewFirst, pixels());
        owner.clear();
        power.setStyleSheet({});
        // Changing the only candidate after sleep makes a second random pick observable.
        const auto previousDirectory = QDir::currentPath();
        const auto restoreDirectory = qScopeGuard([&] { QDir::setCurrent(previousDirectory); });
        QVERIFY(QDir::setCurrent(directory.path()));
        for (auto mode : { sleep::Mode::Wallpaper, sleep::Mode::Overlay }) {
            const QString folder = mode == sleep::Mode::Wallpaper ? "wallpapers" : "screensaver";
            QVERIFY(QDir().mkpath(folder));
            const auto file = folder + "/art.png";
            QImage art(60, 90, QImage::Format_ARGB32);
            art.fill(Qt::green);
            QVERIFY(art.save(file));
            custom.same = true;
            custom.sleep = { mode, sleep::Design::Seal, {} };
            sleep::setCustom(preferences, custom);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
            power.hide();
            QVERIFY(owner.prepareHomeScreen(true));
            power.show();
            const auto original = pixels();
            QVERIFY(!original.isNull());
            owner.clear();
            power.hide();
            QVERIFY(owner.prepareHomeScreen());
            power.show();
            owner.present();
            art.fill(Qt::blue);
            QVERIFY(art.save(file));
            QVERIFY(owner.prepareHomeScreen(true));
            owner.present();
            QCOMPARE(pixels(), original);
            owner.clear();
            power.hide();
            QVERIFY(owner.prepareHomeScreen(true));
            power.show();
            QVERIFY(pixels() != original);
            owner.clear();
        }
        // Every transition from Nickel requests one flash, even from a text-only screen.
        QLabel title(QStringLiteral("My Books"), &window);
        title.adjustSize();
        title.show();
        power.raise();
        for (auto design : { sleep::Design::Seal, sleep::Design::Page }) {
            choose(design);
            for (const auto &paper :
                 { QColor(Qt::white), QColor(140, 140, 140), QColor(Qt::red) }) {
                power.hide();
                auto palette = window.palette();
                palette.setColor(QPalette::Window, paper);
                window.setPalette(palette);
                window.setAutoFillBackground(true);
                window.repaint();
                QVERIFY(owner.prepareHomeScreen());
                power.show();
                owner.present();
                auto *cover = power.findChild<QWidget *>("sleepFrame");
                QVERIFY(cover && !cover->grab().isNull());
                QVERIFY(platform::SleepRefresh::take(window.windowHandle()));
                owner.present();
                QCOMPARE(power.findChild<QWidget *>("sleepFrame"), cover);
                QVERIFY(!cover->grab().isNull());
                QVERIFY(!platform::SleepRefresh::take(window.windowHandle()));
                owner.clear();
            }
        }
        // A last book Kobalt never opened keeps Nickel's screen.
        nickel::selectedPowerBook["ContentID"] = "nickel-book";
        QVERIFY(owner.prepareHomeScreen());
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("nickel-book"));
        QVERIFY(!owner.prepareHomeScreen());
    }

    void homeSleepKeepsPortraitDirection_data()
    {
        QTest::addColumn<bool>("privateBook");
        QTest::newRow("book") << false;
        QTest::newRow("private-book") << true;
    }

    // Nickel can turn its power view upright between sleep and power-off.
    void homeSleepKeepsPortraitDirection()
    {
        using namespace kobalt;
        QFETCH(bool, privateBook);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QVERIFY(storage::writeBookState(
                paths, "book",
                { { "book", "book" }, { "hide_book_on_sleep_screen", privateBook } }));
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Seal);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        nickel::selectedPowerBook = { { "ContentID", "book" }, { "ReadStatus", 1 } };
        nickel::HomeSleepScreen owner(paths, nullptr);
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("book"));

        auto *screen = QGuiApplication::primaryScreen();
        const auto original = screen->orientation();
        const auto restore = qScopeGuard([&] { turn(original); });
        MainWindowView window;
        window.resize(screen->size());
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        const auto present = [&] {
            owner.present();
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            return frame ? frame->grab().toImage() : QImage();
        };
        const auto capture = [&](bool off) {
            return owner.prepareHomeScreen(off) ? present() : QImage();
        };
        turn(Qt::PortraitOrientation);
        const auto asleep = capture(false);
        const auto off = capture(true);
        QVERIFY(!asleep.isNull() && !off.isNull());
        owner.clear();

        turn(Qt::InvertedPortraitOrientation);
        QCOMPARE(screen->orientation(), Qt::InvertedPortraitOrientation);
        QCOMPARE(capture(false), asleep);
        turn(Qt::PortraitOrientation);
        const auto inverted = QTransform().rotate(180);
        owner.clearFrame(); // Cancelled wake.
        QCOMPARE(capture(false), asleep.transformed(inverted));
        QCOMPARE(capture(true), off.transformed(inverted));
        owner.clear();
        QCOMPARE(capture(false), asleep);
        owner.clear();
        turn(Qt::InvertedPortraitOrientation);
        QCOMPARE(capture(true), off);
        for (auto orientation : { Qt::InvertedPortraitOrientation, Qt::LandscapeOrientation,
                                  Qt::InvertedLandscapeOrientation }) {
            owner.clear();
            turn(orientation);
            QVERIFY(owner.prepareHomeScreen());
            turn(Qt::PortraitOrientation);
            QCOMPARE(present(),
                     orientation == Qt::InvertedPortraitOrientation ? asleep.transformed(inverted)
                                                                    : asleep);
        }
    }

    void browserBookAndNickelPowerBook()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        const storage::Paths paths{ directory.path() };
        QVERIFY(storage::writeBookState(paths, "reader", { { "book", "reader" } }));
        QVERIFY(storage::writeBookState(
                paths, "native", { { "book", "native" }, { "hide_book_on_sleep_screen", true } }));
        nickel::selectedPowerBook = { { "ContentID", "native" } };
        nickel::HomeSleepScreen owner(paths, nullptr);
        owner.setOpeningBook("reader", { { "ContentID", "reader" } });
        QTRY_VERIFY(owner.bookReady("reader") && owner.bookReady("native"));
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Stock);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(owner.prepareHomeScreen(false, "reader"));
        owner.setPrivacy("native", false);
        QVERIFY(!owner.prepareHomeScreen(false, "reader"));
        // Reading old settings applies their Cover default without migrating
        // the file during sleep, even when Nickel selects a different book.
        QVERIFY(storage::writeJson(paths.preferences(), {}));
        QVERIFY(owner.prepareHomeScreen(false, "reader"));
        QVERIFY(storage::readJson(paths.preferences()).isEmpty());
        QVERIFY(storage::writeJson(paths.preferences(), { { "schema", 2 } }));
        QVERIFY(!owner.prepareHomeScreen(true, "reader"));
        nickel::selectedPowerBook["ContentID"] = "replacement";
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("replacement"));
        QVERIFY(owner.bookReady("reader"));
        nickel::LibrarySleepSource library;
        library.identity = [] { return QStringLiteral("reader"); };
        owner.setLibrarySource(library);
        owner.setPrivacy("replacement", true);
        QVERIFY(owner.prepareHomeScreen(true));
    }

    void librarySleepSelection()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Stock);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(storage::writeBookState(paths, "public", { { "book", "public" } }));
        QVERIFY(storage::writeBookState(
                paths, "private",
                { { "book", "private" }, { "hide_book_on_sleep_screen", true } }));
        nickel::selectedPowerBook = { { "ContentID", "native" } };
        QString current = "private";
        nickel::HomeSleepScreen owner(paths, nullptr);
        nickel::LibrarySleepSource library;
        library.identity = [&] { return current; };
        owner.setLibrarySource(library);
        QTRY_VERIFY(owner.bookReady("private") && owner.bookReady("native"));
        QVERIFY(owner.prepareHomeScreen());
        current = "public";
        owner.refreshBook();
        // Sleep before the queued read is delivered must use the private fallback.
        QVERIFY(!owner.bookReady("public"));
        QVERIFY(owner.prepareHomeScreen());
        QTRY_VERIFY(owner.bookReady("public"));
        QVERIFY(!owner.prepareHomeScreen());
        owner.setPrivacy(current, true);
        QVERIFY(owner.prepareHomeScreen());
        owner.releaseBooks();
        QVERIFY(!owner.bookReady(current));
        owner.restoreBooks();
        QTRY_VERIFY(owner.bookReady(current));
        QVERIFY(!owner.prepareHomeScreen());
        owner.pauseBookUpdates(true);
        current = "private";
        owner.refreshBook();
        QVERIFY(!owner.bookReady(current));
        owner.pauseBookUpdates(false);
        QTRY_VERIFY(owner.bookReady(current));
        QVERIFY(owner.prepareHomeScreen());
    }

    void homeSleepWhileProfileWriterIsBusy()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Stock);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        QVERIFY(storage::writeBookState(paths, "book", { { "book", "book" } }));
        nickel::selectedPowerBook = { { "ContentID", "book" }, { "ReadStatus", 2 } };
        nickel::HomeSleepScreen owner(paths, nullptr);
        owner.refreshBook();
        QTRY_VERIFY(owner.bookReady("book"));
        // Nickel can display a finished book. A live privacy edit must win even
        // while the checkpoint is still waiting for the profile writer.
        storage::RecordWriter writer;
        QSemaphore entered, release;
        std::atomic_bool timedOut{ false };
        QVERIFY(writer.tryPost([&] {
            entered.release();
            timedOut = !release.tryAcquire(1, 5000);
            return true;
        }));
        const auto unblock = qScopeGuard([&] {
            release.release();
            writer.flush();
        });
        QVERIFY(entered.tryAcquire(1, 5000));
        QVERIFY(!owner.prepareHomeScreen());
        owner.setPrivacy("book", true);
        QVERIFY(owner.prepareHomeScreen());
        QVERIFY(owner.prepareHomeScreen(true));
        owner.setPrivacy("book", false);
        QVERIFY(!owner.prepareHomeScreen(true));
        nickel::selectedPowerBook["ContentID"] = "replacement";
        owner.refreshBook();
        QVERIFY(owner.prepareHomeScreen());
        QVERIFY(owner.prepareHomeScreen(true));
        QVERIFY(!timedOut);
    }

    void homeRandomStatusKeepsBackground_data()
    {
        QTest::addColumn<bool>("privateBook");
        QTest::addColumn<bool>("ambiguous");
        QTest::newRow("known") << false << false;
        QTest::newRow("private") << true << false;
        QTest::newRow("ambiguous-last-book") << false << true;
    }

    // While Kobalt Library is open, its last book takes the place of
    // Nickel's last-read book, even for a book outside My Books.
    void homeScreenFollowsLibraryBook()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QVERIFY(storage::writeBookState(paths, "library-book",
                                        { { "book", "library-book" }, { "percent", 5 } }));
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Seal);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        MainWindowView window;
        window.resize(QGuiApplication::primaryScreen()->size());
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        nickel::HomeSleepScreen owner(paths, nullptr);
        // Nickel's database has no last-read book; the Library supplies it.
        nickel::LibrarySleepSource source;
        source.identity = [] { return QStringLiteral("library-book"); };
        source.book = [](const QString &identity) {
            nickel::LibrarySleepSource::Book book;
            if (identity == "library-book")
                book = { "Moby Dick", "Herman Melville", 12 };
            return book;
        };
        owner.setLibrarySource(source);
        QTRY_VERIFY(owner.bookReady("library-book"));
        QVERIFY(owner.prepareHomeScreen());
        owner.present();
        auto *frame = power.findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        QSize size = window.size();
        size = QSize(qMin(size.width(), size.height()), qMax(size.width(), size.height()));
        sleep::Snapshot expected;
        expected.image = QImage(size, QImage::Format_RGB32);
        expected.image.fill(Qt::white);
        expected.orientation = Qt::PortraitOrientation;
        expected.mode = sleep::Mode::Plain;
        expected.design = sleep::Design::Seal;
        expected.tile = sleep::Tile::None;
        expected.place = sleep::place(preferences, {}, sleep::look(preferences, false, {}));
        expected.dimPage = false;
        expected.percent = 12;
        expected.progress = strings::get("sleep.percent_read").arg(strings::percentArgument(12));
        expected.details.title = "Moby Dick";
        expected.details.author = "Herman Melville";
        QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                 reader::sleepDesignImage(expected.image, expected, 67,
                                          reader::SleepStatus::Charging));
        owner.clear();
    }

    void homeScreenShowsLibraryLogoWithoutBook()
    {
        using namespace kobalt;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        // A style that needs a book; the Library's own screen ignores it.
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Seal);
        QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        MainWindowView window;
        window.resize(QGuiApplication::primaryScreen()->size());
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        nickel::HomeSleepScreen owner(paths, nullptr);
        // The Library is open and has opened no book yet.
        nickel::LibrarySleepSource source;
        source.identity = [] { return QString(); };
        source.open = [] { return true; };
        owner.setLibrarySource(source);
        for (const bool poweredOff : { false, true }) {
            QVERIFY(owner.prepareHomeScreen(poweredOff));
            owner.present();
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(frame);
            const auto image = frame->grab().toImage().convertToFormat(QImage::Format_RGB32);
            // Asleep: black on white. Powered off: white on black.
            const int paper = poweredOff ? 0 : 255;
            QCOMPARE(qGray(image.pixel(5, image.height() - 5)), paper);
            int logo = 0;
            const QRect middle(image.width() * 2 / 5, image.height() * 2 / 5, image.width() / 5,
                               image.height() / 5);
            for (int y = middle.top(); y <= middle.bottom(); ++y)
                for (int x = middle.left(); x <= middle.right(); ++x)
                    logo += qAbs(qGray(image.pixel(x, y)) - paper) > 128;
            QVERIFY2(logo > middle.width() * middle.height() / 20,
                     "Kobalt's logo is missing from the middle of the screen");
            owner.clear();
        }
    }

    void homeRandomStatusKeepsBackground()
    {
        using namespace kobalt;
        QFETCH(bool, privateBook);
        QFETCH(bool, ambiguous);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const storage::Paths paths{ directory.path() };
        QVERIFY(storage::writeBookState(paths, "book",
                                        { { "book", "book" },
                                          { "percent", 42 },
                                          { "hide_book_on_sleep_screen", privateBook } }));

        MainWindowView window;
        window.resize(QGuiApplication::primaryScreen()->size());
        window.setStyleSheet("background-color: red;");
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        nickel::HomeSleepScreen owner(paths, nullptr);
        if (!ambiguous) {
            nickel::selectedPowerBook = { { "ContentID", "book" },
                                          { "ReadStatus", 1 },
                                          { "___PercentRead", 42 } };
            owner.refreshBook();
            QTRY_VERIFY(owner.bookReady("book"));
        }
        const auto pixels = [&] {
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            if (!frame)
                return QByteArray();
            const auto image = frame->grab().toImage().convertToFormat(QImage::Format_RGB32);
            return QCryptographicHash::hash(
                    QByteArrayView(reinterpret_cast<const char *>(image.constBits()),
                                   image.sizeInBytes()),
                    QCryptographicHash::Sha256);
        };
        const auto show = [&](bool off) {
            power.hide();
            if (!owner.prepareHomeScreen(off))
                return QByteArray();
            power.show();
            owner.present();
            return pixels();
        };
        const auto choose = [&](sleep::Design sleeping, sleep::Design poweredOff) {
            QJsonObject preferences;
            sleep::Custom custom;
            custom.same = false;
            custom.sleep = { sleep::Mode::Page, sleeping, {} };
            custom.off = { sleep::Mode::Plain, poweredOff, {} };
            sleep::setCustom(preferences, custom);
            sleep::setDesign(preferences, sleep::Design::Custom);
            QVERIFY(storage::writePreferences(paths.preferences(), preferences));
        };
        // Fixed statuses supply pixel references over both configured backgrounds.
        using Frames = std::array<QByteArray, 3>;
        QByteArray repeatedSleep;
        const auto capture = [&](bool interruptedWake = false) {
            battery = { 67, true, false };
            Frames frames;
            frames[0] = show(false);
            if (interruptedWake) {
                // Nickel can repeat sleep while the same book is already asleep.
                owner.clearFrame();
                repeatedSleep = show(false);
            }
            battery = { 67, false, false };
            batteryChanged();
            owner.present();
            frames[1] = pixels();
            // Cancelled wake drops the overlay but never completes the wake.
            if (interruptedWake)
                owner.clearFrame();
            frames[2] = show(true);
            owner.clear(); // Waking ends this choice.
            return frames;
        };
        QVector<Frames> fixed;
        for (const auto candidate : sleep::customStatuses) {
            if (!sleep::eligibleStatus(candidate))
                continue;
            choose(candidate, candidate);
            const auto reference = capture();
            for (const auto &image : reference)
                QVERIFY(!image.isEmpty());
            QVERIFY2(!fixed.contains(reference),
                     "The fixture must distinguish the eligible statuses");
            fixed.append(reference);
        }
        choose(sleep::Design::Random, sleep::Design::Random);
        const auto first = capture(true);
        QCOMPARE(repeatedSleep, first[0]);
        const auto second = capture();
        QVERIFY(fixed.contains(first));
        QVERIFY(fixed.contains(second));
        QVERIFY(first != second);
        // Direct power-off also uses its layer's random status.
        const auto direct = show(true);
        QVERIFY(std::any_of(fixed.begin(), fixed.end(),
                            [&](const Frames &frames) { return frames[2] == direct; }));
        owner.clear();
        choose(sleep::Design::Seal, sleep::Design::Pill);
        const auto manual = capture();
        choose(sleep::Design::Random, sleep::Design::Pill);
        const auto fixedOff = capture();
        QCOMPARE(fixedOff[2], manual[2]);
        choose(sleep::Design::Seal, sleep::Design::Random);
        const auto fixedSleep = capture();
        QCOMPARE(fixedSleep[0], manual[0]);
        QCOMPARE(fixedSleep[1], manual[1]);
        QVERIFY(std::any_of(fixed.begin(), fixed.end(),
                            [&](const Frames &frames) { return frames[2] == fixedSleep[2]; }));
    }

    void snapshotSaveUsesTheSelectedVolume()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const kobalt::storage::Paths paths{ directory.path() };
        {
            kobalt::nickel::selectedPowerBook = { { "ContentID", "book" },
                                                  { "DateLastRead", "2026-10-24T09:00:00Z" } };
            kobalt::sleep::Snapshot snapshot;
            snapshot.image = QImage(100, 200, QImage::Format_RGB32);
            snapshot.image.fill(Qt::gray);
            snapshot.orientation = Qt::PortraitOrientation;
            snapshot.mode = kobalt::sleep::Mode::Page;
            kobalt::nickel::HomeSleepScreen screen(paths, nullptr);
            screen.remember(snapshot, "book");
            screen.finishSave();
            QVERIFY(QFile::exists(paths.sleepScreen()));
            QSemaphore entered, release;
            std::atomic_bool timedOut{ false };
            kobalt::storage::queueSleepSnapshotWork("hold", [&] {
                entered.release();
                timedOut = !release.tryAcquire(1, 5000);
            });
            QVERIFY(entered.tryAcquire(1, 5000));
            {
                kobalt::mainthread::Interaction interactive([] { return true; });
                // Both the old file and the held worker remain until these calls return.
                screen.remember(snapshot, "book");
                screen.forget();
                screen.clear();
                QVERIFY(QFile::exists(paths.sleepScreen()));
            }
            release.release();
            screen.finishSave();
            QVERIFY(!timedOut);
            QVERIFY(!QFile::exists(paths.sleepScreen()));
            {
                kobalt::nickel::HomeSleepScreen retiring(paths, nullptr);
                retiring.remember(snapshot, "book");
            }
            // Accepted work owns its input even after the screen owner goes away.
            kobalt::storage::finishSleepSnapshotWork();
            QVERIFY(QFile::exists(paths.sleepScreen()));
            screen.forget();
            screen.finishSave();
        }
    }

    void init()
    {
        kobalt::battery = { 67, true, false };
        kobalt::nickel::selectedPowerBook.clear();
    }

    void initTestCase()
    {
        QVERIFY(kobalt::ui::initializeInterfaceFonts(kobalt::AssetBundle(
                QStringLiteral(KOBALT_TEST_ASSET_ROOT), QStringLiteral(KOBALT_VERSION))));
    }

    void homeSleepUsesSavedBackdropAndInvalidatesOnOpening_data()
    {
        QTest::addColumn<bool>("card");
        QTest::newRow("default-bookmark") << false;
        QTest::newRow("explicit-card") << true;
    }

    void homeSleepUsesSavedBackdropAndInvalidatesOnOpening()
    {
        QFETCH(bool, card);
        const auto tile = card ? kobalt::sleep::Tile::Card : kobalt::sleep::Tile::Bookmark;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const kobalt::storage::Paths paths{ directory.path() };
        {
            kobalt::nickel::selectedPowerBook = { { "ContentID", "book" },
                                                  { "DateLastRead", "2026-10-24T09:00:00Z" } };
            MainWindowView window;
            window.resize(800, 1200);
            AbstractPowerView power(&window);
            power.setGeometry(window.rect());
            window.show();
            power.show();
            kobalt::sleep::Snapshot snapshot;
            snapshot.image = QImage(window.size(), QImage::Format_RGB32);
            snapshot.image.fill(Qt::gray);
            snapshot.orientation = Qt::PortraitOrientation;
            snapshot.progress = "42% read";
            snapshot.mode = kobalt::sleep::Mode::Page;
            QJsonObject preferences{ { "schema", 1 }, { "sleep_screen", "page" } };
            if (card)
                preferences["sleep_tile"] = "card";
            QVERIFY(kobalt::storage::writeJson(paths.preferences(), preferences));
            const auto expected = [&](kobalt::reader::SleepStatus status, int battery) {
                return kobalt::reader::sleepScreenImage(snapshot.image, snapshot.progress, {},
                                                        false, battery, status, true, tile);
            };
            {
                kobalt::nickel::HomeSleepScreen screen(paths, nullptr);
                screen.remember(snapshot, "book");
                // The file is written on another thread. Every later use of it
                // waits for that write first.
                screen.finishSave();
                QVERIFY(QFile::exists(paths.sleepScreen()));
            }
            // A new owner simulates Nickel starting with only the saved file.
            kobalt::nickel::HomeSleepScreen screen(paths, nullptr);
            screen.prepare(true);
            screen.present();
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(frame);
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Charging, 67));
            QCoreApplication::processEvents();
            PaintCounter paints;
            frame->installEventFilter(&paints);
            kobalt::batteryChanged();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            QCOMPARE(paints.count, 0);

            kobalt::battery.percent = 68;
            kobalt::batteryChanged();
            QTRY_VERIFY(paints.count > 0);
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Charging, 68));
            kobalt::battery = { 68, false, false };
            kobalt::batteryChanged();
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Sleeping, 68));
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            paints.count = 0;
            kobalt::battery = { 67, false, false };
            kobalt::batteryChanged();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
            QCOMPARE(paints.count, 0);
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Sleeping, 67));
            kobalt::battery = { 100, true, false };
            kobalt::batteryChanged();
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Charging, 100));
            kobalt::battery = { 100, true, true };
            kobalt::batteryChanged();
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::Charged, 100));
            screen.clear();
            // A later book invalidates persisted data even without a hook,
            // for example after a database change while Nickel was stopped.
            kobalt::nickel::selectedPowerBook = { { "ContentID", "other" },
                                                  { "DateLastRead", "2026-10-24T09:00:01Z" } };
            screen.prepare(true);
            screen.present();
            QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
            kobalt::nickel::selectedPowerBook = { { "ContentID", "book" },
                                                  { "DateLastRead", "2026-10-24T09:00:00Z" } };
            screen.prepare(false);
            screen.present();
            QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
            screen.forget();
            screen.finishSave();
            QVERIFY(!QFile::exists(paths.sleepScreen()));
            screen.prepare(true);
            screen.present();
            QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
            screen.remember(snapshot, "book");
            // Preparing waits for the background write before it reads the file.
            screen.prepare(true, true);
            QVERIFY(QFile::exists(paths.sleepScreen()));
            power.hide();
            power.show();
            frame = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(frame);
            QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                     expected(kobalt::reader::SleepStatus::PoweredOff, 100));
            screen.clear();
            QVERIFY(QFile::remove(paths.sleepScreen()));
            screen.prepare(true);
            screen.present();
            QVERIFY(power.findChild<QWidget *>("sleepFrame"));
            kobalt::nickel::selectedPowerBook = { { "ContentID", "later" },
                                                  { "DateLastRead", "2026-10-24T10:00:00Z" } };
            screen.clear();
            screen.prepare(true);
            screen.present();
            QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
            kobalt::nickel::selectedPowerBook = { { "ContentID", "book" },
                                                  { "DateLastRead", "2026-10-24T09:00:00Z" } };
            // Random changes the status over the cached backdrop. A cached page
            // cannot supply a Custom layer that asks for a different background.
            using namespace kobalt;
            sleep::Custom custom;
            custom.sleep = { sleep::Mode::Plain, sleep::Design::Random, {} };
            sleep::setDesign(preferences, sleep::Design::Custom);
            for (const auto mode : { sleep::Mode::Plain, sleep::Mode::Page }) {
                custom.sleep.backdrop = mode;
                sleep::setCustom(preferences, custom);
                QVERIFY(storage::writePreferences(paths.preferences(), preferences));
                screen.remember(snapshot, "book");
                screen.finishSave();
                nickel::HomeSleepScreen restored(paths, nullptr);
                restored.prepare(true, true);
                restored.present();
                auto *image = power.findChild<QWidget *>("sleepFrame");
                if (mode == sleep::Mode::Plain) {
                    QVERIFY(!image);
                    continue;
                }
                QVERIFY(image);
                const auto rendered = image->grab().toImage().convertToFormat(QImage::Format_RGB32);
                bool matches = false;
                for (const auto candidate : sleep::customStatuses) {
                    if (!sleep::eligibleStatus(candidate))
                        continue;
                    auto reference = snapshot;
                    const auto look = sleep::look(preferences, true, candidate);
                    reference.design = look.design;
                    reference.tile = look.tile;
                    reference.place = sleep::place(preferences, {}, look);
                    matches |= rendered
                            == reader::sleepDesignImage(reference.image, reference, 100,
                                                        reader::SleepStatus::PoweredOff);
                }
                QVERIFY(matches);
            }
        }
    }

    void powerOffUsesPreparedBackdrop_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("card");
        QTest::newRow("light-default-bookmark") << false << false;
        QTest::newRow("dark-default-bookmark") << true << false;
        QTest::newRow("light-explicit-card") << false << true;
        QTest::newRow("dark-explicit-card") << true << true;
    }

    void powerOffUsesPreparedBackdrop()
    {
        QFETCH(bool, dark);
        QFETCH(bool, card);
        const auto tile = card ? kobalt::sleep::Tile::Card : kobalt::sleep::Tile::Bookmark;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MainWindowView window;
        window.resize(800, 1200);
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        kobalt::nickel::HomeSleepScreen screen({ directory.path() }, nullptr);
        kobalt::sleep::Snapshot snapshot;
        snapshot.image = QImage(window.size(), QImage::Format_RGB32);
        snapshot.image.fill(Qt::gray);
        snapshot.orientation = Qt::PortraitOrientation;
        snapshot.progress = "42% read";
        snapshot.remaining = "37 min to go";
        snapshot.dark = dark;
        snapshot.mode = kobalt::sleep::Mode::Page;
        snapshot.percent = 42;
        if (card)
            snapshot.tile = kobalt::sleep::Tile::Card;
        screen.preparePowerOff(snapshot);
        // No storage is needed after preparation, including during shutdown.
        QVERIFY(directory.remove());
        power.hide();
        power.show();
        auto *frame = power.findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        const auto expected = kobalt::reader::sleepScreenImage(
                snapshot.image, snapshot.progress, snapshot.remaining, dark, 67,
                kobalt::reader::SleepStatus::PoweredOff, true, tile, 42);
        const auto rendered = frame->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(rendered, expected);
        QCOMPARE(rendered,
                 kobalt::reader::sleepScreenImage(
                         snapshot.image, snapshot.progress, snapshot.remaining, !dark, 67,
                         kobalt::reader::SleepStatus::PoweredOff, true, tile, 42));
        const auto area = kobalt::reader::sleepScreenCardRect(rendered.size(), true, tile);
        QCOMPARE(rendered.pixel(area.center().x(), area.top() + 4), qRgb(0, 0, 0));
        QCOMPARE(rendered.pixel(area.left(), area.top() + 10), qRgb(255, 255, 255));
        const auto capture = qEnvironmentVariable("KOBALT_POWER_CAPTURE_ROOT");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            QVERIFY(rendered.save(capture + "/power-off-"
                                  + QString::fromLatin1(QTest::currentDataTag()) + ".png"));
        }
        QCOMPARE(kobalt::reader::sleepStatusText(kobalt::reader::SleepStatus::PoweredOff),
                 kobalt::strings::get("sleep.powered_off"));
        screen.clear();
        QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
        power.hide();
        power.show();
        QVERIFY(!power.findChild<QWidget *>("sleepFrame"));
    }

    void powerOffKeepsSelectedDesign_data()
    {
        QTest::addColumn<int>("design");
        QTest::addColumn<bool>("landscape");
        for (auto design : { kobalt::sleep::Design::Seal, kobalt::sleep::Design::Widgets })
            QTest::newRow(qPrintable(kobalt::sleep::value(design))) << int(design) << false;
        QTest::newRow("landscape-seal") << int(kobalt::sleep::Design::Seal) << true;
    }

    void powerOffKeepsSelectedDesign()
    {
        QFETCH(int, design);
        QFETCH(bool, landscape);
        auto *display = QGuiApplication::primaryScreen();
        const auto original = display->orientation();
        const auto restore = qScopeGuard([&] { turn(original); });
        turn(landscape ? Qt::LandscapeOrientation : Qt::PortraitOrientation);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        MainWindowView window;
        window.resize(landscape ? QSize(1200, 800) : QSize(800, 1200));
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        kobalt::nickel::HomeSleepScreen screen({ directory.path() }, nullptr);
        kobalt::sleep::Snapshot snapshot;
        snapshot.image = QImage(window.size(), QImage::Format_RGB32);
        snapshot.image.fill(Qt::gray);
        snapshot.orientation = display->orientation();
        snapshot.mode = kobalt::sleep::Mode::Cover;
        snapshot.design = kobalt::sleep::Design(design);
        snapshot.details.title = "Coverless shutdown check";
        snapshot.details.todayMilliseconds = 60000;
        snapshot.percent = 42;
        screen.preparePowerOff(snapshot);
        power.hide();
        power.show();
        auto *frame = power.findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        QCOMPARE(frame->grab().toImage().convertToFormat(QImage::Format_RGB32),
                 kobalt::reader::sleepDesignImage(snapshot.image, snapshot, 67,
                                                  kobalt::reader::SleepStatus::PoweredOff));
    }

    // A one-point change on Framed repaints just the changed battery pixels in panel coordinates.
    void framedChargingDamage()
    {
        using namespace kobalt;
        auto *screen = QGuiApplication::primaryScreen();
        const auto original = screen->orientation();
        const auto restore = qScopeGuard([&] { turn(original); });
        turn(Qt::PortraitOrientation);
        MainWindowView window;
        window.resize(1072, 1448);
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        window.show();
        power.show();
        for (auto orientation :
             { Qt::PortraitOrientation, Qt::LandscapeOrientation, Qt::InvertedPortraitOrientation,
               Qt::InvertedLandscapeOrientation }) {
            auto presentation = nickel::makeWindowPresentation(nullptr, true);
            sleep::Snapshot shot;
            shot.design = sleep::Design::Framed;
            shot.mode = sleep::Mode::Cover;
            const bool sideways = screen->isLandscape(orientation);
            QImage backdrop(sideways ? window.size().transposed() : window.size(),
                            QImage::Format_RGB32);
            backdrop.fill(Qt::gray);
            shot.coverArea = QRect(60, 40, 400, 600);
            QVector<QImage> underlay;
            auto image = reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Charging,
                                                  &underlay);
            QVERIFY(presentation->presentSleepScreen(image, orientation, true));
            auto *frame = power.findChild<QWidget *>("sleepFrame");
            QVERIFY(frame);
            QCoreApplication::processEvents();
            const auto before = frame->grab().toImage();
            QVERIFY(platform::SleepRefresh::take(window.windowHandle()));
            PaintCounter paints;
            frame->installEventFilter(&paints);
            const auto area = reader::repaintSleepStatus(image, underlay, shot, 68,
                                                         reader::SleepStatus::Charging);
            QVERIFY(presentation->updateSleepScreen(image, area));
            QTRY_VERIFY(paints.count > 0);
            frame->removeEventFilter(&paints);
            const auto changed = render::imageDamage(before, frame->grab().toImage());
            QVERIFY(!changed.isEmpty());
            QVERIFY(changed.width() < frame->width() / 4 && changed.height() < frame->height() / 4);
            QCOMPARE(paints.damage, QRegion(changed));
            QVERIFY(!platform::SleepRefresh::take(window.windowHandle()));
        }
    }

    void nativeViewOwnsTheFrameAndInput()
    {
        MainWindowView window;
        window.resize(800, 1200);
        auto *power = new AbstractPowerView(&window);
        power->setGeometry(window.rect());
        window.show();
        power->show();
        auto presentation = kobalt::nickel::makeWindowPresentation(nullptr, true);
        QImage image(window.size(), QImage::Format_RGB32);
        image.fill(Qt::white);
        QVERIFY(presentation->presentSleepScreen(image, Qt::PortraitOrientation));
        auto *frame = power->findChild<QWidget *>("sleepFrame");
        QVERIFY(frame);
        QVERIFY(frame->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(frame->focusPolicy(), Qt::NoFocus);
        power->resize(600, 900);
        QCOMPARE(frame->size(), power->size());
        delete power;
        QVERIFY(!presentation->updateSleepScreen(image, image.rect()));
        QVERIFY(!presentation->presentSleepScreen(image, Qt::PortraitOrientation));
        presentation->clearSleepScreen();
    }

    void sleepHandoffPaintsAfterPinUnlock()
    {
        MainWindowView window;
        window.resize(400, 600);
        PaintProbe pin(&window);
        pin.setGeometry(window.rect());
        pin.color = Qt::black;
        window.show();
        pin.show();
        QCoreApplication::processEvents();
        QVERIFY(pin.paints > 0);

        QWidget reader;
        reader.resize(window.size());
        reader.show();
        QCoreApplication::processEvents();
        auto presentation = kobalt::nickel::makeWindowPresentation(&reader, true);
        presentation->pauseBackground(true);
        pin.hide();
        AbstractPowerView power(&window);
        power.setGeometry(window.rect());
        PaintProbe sleep(&power);
        sleep.setGeometry(power.rect());
        sleep.color = Qt::gray;
        power.show();
        sleep.show();
        QCOMPARE(sleep.paints, 0);

        presentation->resumeAndRepaintBackground();
        QVERIFY(window.updatesEnabled());
        QVERIFY(sleep.paints > 0);
        QCOMPARE(sleep.painted, sleep.color);
    }

    // The Library shows its book list through a graphics scene, which makes
    // the list a top-level widget of its own. Pausing the background must
    // leave it able to paint, or the Library stops drawing after its header.
    void pauseKeepsTheReadersSceneWidgets()
    {
        QWidget nickel;
        nickel.show();
        QWidget reader;
        auto *view = new QGraphicsView(&reader);
        auto *scene = new QGraphicsScene(view);
        view->setScene(scene);
        auto *list = new QWidget;
        scene->addWidget(list);
        reader.show();
        QCoreApplication::processEvents();
        QVERIFY(list->isWindow() && list->isVisible());

        auto presentation = kobalt::nickel::makeWindowPresentation(&reader, false);
        presentation->pauseBackground(false);
        QVERIFY(!nickel.updatesEnabled());
        QVERIFY(list->updatesEnabled());
        presentation->resumeBackground();
        QVERIFY(nickel.updatesEnabled());
    }

    // Over a reader that is a page of Nickel's window, Nickel's dialogs are
    // child widgets of that window. They keep Nickel's Large Print scale;
    // the reader's own dialogs do not.
    void pageDialogsKeepNickelsFontScale()
    {
        MainWindowView window;
        window.resize(400, 600);
        QWidget reader(&window);
        reader.setGeometry(window.rect());
        window.show();
        QCoreApplication::processEvents();
        QVERIFY(!reader.isWindow() && reader.isVisible());
        auto presentation = kobalt::nickel::makeWindowPresentation(&reader, false);

        QWidget nickel(&window);
        nickel.setObjectName("N3Dialog");
        nickel.setGeometry(50, 100, 300, 200);
        QWidget own(&reader);
        own.setObjectName("N3Dialog");
        nickel.show();
        own.show();
        QCoreApplication::processEvents();
        const auto scaled = [](const QWidget &dialog) {
            return dialog.findChild<QObject *>(QStringLiteral("kobaltNativeDialogScale"),
                                               Qt::FindDirectChildrenOnly)
                    != nullptr;
        };
        QVERIFY(scaled(nickel));
        QVERIFY(!scaled(own));
    }

    // Kobalt's Library logo screen on Kobo shows a short bookmark with only
    // the status. Other screens without a figure, such as the Library sleep
    // frame on desktop and Kindle, keep the full bookmark.
    void libraryLogoBookmarkIsShort()
    {
        const QSize size(1072, 1448);
        auto shot = kobalt::sleep::privateSnapshot(size);
        shot.design = kobalt::sleep::Design::Bookmark;
        shot.tile = kobalt::sleep::Tile::Bookmark;
        auto logo = shot;
        logo.statusOnly = true;
        const auto full = kobalt::reader::sleepStatusAreas(size, shot);
        const auto shortArea = kobalt::reader::sleepStatusAreas(size, logo);
        QCOMPARE(full.size(), 1);
        QCOMPARE(shortArea.size(), 1);
        QCOMPARE(full.first(),
                 kobalt::reader::sleepScreenCardRect(size, false, kobalt::sleep::Tile::Bookmark));
        QVERIFY(shortArea.first().height() < full.first().height());

        // The painted bookmark ends inside its short area.
        const auto image = kobalt::reader::sleepDesignImage(logo.image, logo, -1,
                                                            kobalt::reader::SleepStatus::Sleeping);
        const auto area = shortArea.first();
        int lowestInk = -1;
        for (int y = 0; y < image.height(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                if (qGray(image.pixel(x, y)) < 128)
                    lowestInk = y;
        QVERIFY(lowestInk >= area.top());
        QVERIFY(lowestInk <= area.bottom());
    }

    void handoffCompletesDeferredChildPaints()
    {
        MainWindowView window;
        window.resize(400, 600);
        PaintProbe background(&window);
        background.setGeometry(window.rect());
        background.color = Qt::black;
        window.show();
        background.show();
        QWidget reader;
        reader.show();
        QCoreApplication::processEvents();

        const int deferred = background.deferredUpdates;
        background.repaintAgain = true;
        background.repaint();
        QCOMPARE(background.painted, QColor(Qt::black));
        QCOMPARE(background.color, QColor(Qt::gray));
        QCOMPARE(background.deferredUpdates, deferred);
        auto presentation = kobalt::nickel::makeWindowPresentation(&reader, true);
        presentation->pauseBackground(true);
        presentation->resumeAndRepaintBackground();
        QCOMPARE(background.deferredUpdates, deferred + 1);
        QCOMPARE(background.painted, background.color);
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    PowerScreenTests tests;
    QTimer::singleShot(0, &app, [&] { app.exit(QTest::qExec(&tests, argc, argv)); });
    return app.exec();
}

#include "kobo_power_screen.moc"
