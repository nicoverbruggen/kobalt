#include "app/library/library_view.h"
#include "app/reader_window.h"
#include "hosts/kindle/dictionary.h"
#include "hosts/kindle/window.h"
#include "hosts/shared/start_screen.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/book_fixtures.h"
#include "support/engine_fixtures.h"
#include "support/input_clock.h"
#include "support/main_thread.h"
#include "support/reader_inputs.h"
#include "support/reading_density.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QPushButton>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace kobalt;

namespace kobalt::kindle {
// The dictionaries on a Kindle need libmobi, which the desktop build does not have.
std::unique_ptr<DictionaryService> installedDictionaries(const QString &, const QString &,
                                                         const QByteArray &)
{
    return {};
}
} // namespace kobalt::kindle

class KindleWindowTests final : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void finishedBookStartsAgain();
    void sleepDuringOpening_data();
    void sleepDuringOpening();
    void sleepAndUsbExit_data();
    void sleepAndUsbExit();

private:
    std::unique_ptr<QTemporaryDir> directory;
    std::unique_ptr<kindle::Window> window;
    QString book;

    QByteArray script(const QString &name, const QByteArray &body) const;
    void show();

    bool settled() const
    {
        return window->readerWindow() && window->readerWindow()->isVisible()
                && !window->readerWindow()->automation().busy();
    }

    QJsonObject state() const { return window->readerWindow()->automation().inspect(); }
};

void KindleWindowTests::init()
{
    directory = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/kobalt-kindle-XXXXXX");
    QVERIFY(directory->isValid());
    const auto library = directory->filePath("documents");
    QVERIFY(QDir().mkpath(library));
    QVERIFY(test::writeBook(library, "text.epub", test::engineBook()));
    book = library + "/text.epub";
    // The device is awake and its radio is on, but no connection arrives.
    const auto properties =
            script("lipc-get", "case \"$*\" in *powerd*state*) echo active;; *) echo 1;; esac");
    const auto bridge = script("power-bridge", "echo ready; exec cat > /dev/null");
    QVERIFY(!properties.isEmpty() && !bridge.isEmpty());
    qputenv("KOBALT_KINDLE_TEST_LIPC_GET", properties);
    qputenv("KOBALT_KINDLE_POWER_BRIDGE", bridge);
}

QByteArray KindleWindowTests::script(const QString &name, const QByteArray &body) const
{
    QFile file(directory->filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write("#!/bin/sh\n" + body + '\n') < 0
        || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return {};
    return file.fileName().toUtf8();
}

void KindleWindowTests::cleanup()
{
    if (window) {
        window->closeBook();
        QTRY_VERIFY(window->idle());
    }
    window.reset();
    directory.reset();
}

void KindleWindowTests::show()
{
    window = std::make_unique<kindle::Window>(storage::Paths{ directory->filePath("profile") },
                                              test::readerFonts(), test::readerPlaceholder(),
                                              directory->filePath("documents"));
    window->resize(1072, 1448);
    window->show();
    window->startDeviceLifecycle();
    QVERIFY(QTest::qWaitForWindowExposed(window.get()));
}

// A book marked as finished in the Library opens at the start, as on the other devices.
void KindleWindowTests::finishedBookStartsAgain()
{
    show();
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    const int first = state().value("page").toInt();
    test::skipPageTurnWindow();
    window->readerWindow()->pageButton(1);
    QTRY_VERIFY(settled() && state().value("page").toInt() == first + 1);
    window->closeBook();
    QTRY_VERIFY(window->idle());
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    start->library()->markBook(QFileInfo(book).absoluteFilePath(), library::Book::Mark::Finished);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(settled());
    QCOMPARE(state().value("page").toInt(), first);
}

void KindleWindowTests::sleepDuringOpening_data()
{
    QTest::addColumn<bool>("sync");
    QTest::newRow("loading") << false;
    QTest::newRow("sync") << true;
}

// A Kindle that falls asleep while a book opens shows the working book after it wakes.
void KindleWindowTests::sleepDuringOpening()
{
    QFETCH(bool, sync);
    show();
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    // The first opening also waits until the device is ready.
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    window->closeBook();
    QTRY_VERIFY(window->idle());
    if (sync)
        QVERIFY(storage::writeJson(storage::Paths{ directory->filePath("profile") }.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "http://127.0.0.1:9" },
                                     { "username", "reader" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "kindle" },
                                     { "automatic", true } }));
    window->openBook(book);
    QVERIFY(!window->idle());
    if (sync) {
        // The new window starts its sync in the next pass, and the opening waits briefly for it.
        while (!window->readerWindow())
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
        bool started = false;
        QTimer::singleShot(0, window.get(), [&started] { started = true; });
        while (!started)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    }
    QCOMPARE(opened.count(), 1);
    window->simulatePowerEvent("goingToScreenSaver");
    if (!sync) {
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 5000);
        QVERIFY(window->readerWindow()->asleep());
    }
    window->simulatePowerEvent("outOfScreenSaver");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 5000);
    QTRY_VERIFY(settled());
}

void KindleWindowTests::sleepAndUsbExit_data()
{
    QTest::addColumn<bool>("usb");
    QTest::addColumn<bool>("refuseSave");
    QTest::newRow("usb") << true << false;
    QTest::newRow("usb-with-save-error") << true << true;
    QTest::newRow("terminate-asleep-with-save-error") << false << true;
}

// The launcher must regain control even when a failed checkpoint would normally ask for Retry.
void KindleWindowTests::sleepAndUsbExit()
{
    QFETCH(bool, usb);
    QFETCH(bool, refuseSave);
    show();
    window->openBook(book);
    QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
    QPointer<ReaderWindow> reader = window->readerWindow();
    reader->checkpoint();
    const auto saved = [&] { return window->savedState(book).value("position").toString(); };
    const auto before = saved();
    QVERIFY(!before.isEmpty());
    if (refuseSave) {
        QVERIFY(storage::profileTransaction(directory->filePath("profile"), [](QSqlDatabase &db) {
            return QSqlQuery(db).exec(
                    "CREATE TRIGGER refuse_checkpoint BEFORE UPDATE ON book_state "
                    "BEGIN SELECT RAISE(ABORT,'test'); END");
        }));
    }
    reader->automation().scriptedPageButton(1);
    QTRY_VERIFY(settled() && state().value("position").toString() != before);
    const auto after = state().value("position").toString();
    QVERIFY(!after.isEmpty());
    QSignalSpy closed(window.get(), &kindle::Window::bookClosed);
    bool usbDeadline = false;
    if (usb) {
        window->simulatePowerEvent("userstoreIsLikelyToUnMount");
        usbDeadline = reader && reader->findChild<QTimer *>("usbSaveDeadline");
    } else {
        window->simulatePowerEvent("goingToScreenSaver");
        QVERIFY(reader->asleep());
        window->close();
    }
    const auto retry = [&] {
        return reader ? reader->findChild<QPushButton *>("closeSaveRetry") : nullptr;
    };
    QTRY_VERIFY(window->idle() || retry());
    if (!window->idle()) {
        // Let the controller finish before cleanup destroys the window on failure.
        QVERIFY(storage::profileTransaction(directory->filePath("profile"), [](QSqlDatabase &db) {
            return QSqlQuery(db).exec("DROP TRIGGER IF EXISTS refuse_checkpoint");
        }));
        retry()->click();
        QTRY_VERIFY(window->idle());
        QFAIL("Kindle exit is waiting for input behind the last frame");
    }
    if (usb && refuseSave)
        QVERIFY(usbDeadline);
    QCOMPARE(closed.count(), 1);
    QVERIFY(!window->isVisible());
    QCOMPARE(saved(), refuseSave ? before : after);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    auto &assets = test::readerAssets();
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    ui::setDensity(300);
    readingPpi.store(300);
    app.setFont(ui::interfaceFont());
    KindleWindowTests tests;
    QTimer::singleShot(0, &app, [&] {
        mainthread::checkEventsOnly(true);
        app.exit(QTest::qExec(&tests, argc, argv));
    });
    return app.exec();
}

#include "window_test.moc"
