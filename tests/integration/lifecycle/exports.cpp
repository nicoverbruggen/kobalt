#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

void ReaderLifecycleTests::annotationExportOwnerDestruction_data()
{
    QTest::addColumn<bool>("destroyObserver");
    QTest::newRow("observer") << true;
    QTest::newRow("operation") << false;
}

void ReaderLifecycleTests::annotationExportOwnerDestruction()
{
    QFETCH(bool, destroyObserver);

    struct Gate
    {
        std::atomic_bool entered{ false }, released{ false };
    };

    const auto gate = std::make_shared<Gate>();
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto reader = std::make_unique<QWidget>();
    reader->resize(600, 900);
    auto exporter = reader::directoryAnnotationExporter(
            reader.get(), directory.path(), [gate](const QUrl &url, const QByteArray &bytes) {
                gate->entered = true;
                while (!gate->released)
                    QThread::msleep(1);
                return platform::writeLocalExport(url, bytes);
            });

    QSemaphore profileSaved;
    storage::RecordWriter profileWriter;

    struct Release
    {
        std::shared_ptr<Gate> gate;

        ~Release() { gate->released = true; }
    } release{ gate };

    int replies = 0;
    exporter->start({ "book.zip", "Book", "HTML", [] { return QByteArray("archive"); },
                      [] { return true; }, [] { return true; } },
                    [&](AnnotationExportResult) { ++replies; });
    auto *confirm = reader->findChild<QPushButton *>("annotationExportConfirm");
    QVERIFY(confirm);
    confirm->click();
    QTRY_VERIFY(gate->entered.load());
    QVERIFY(profileWriter.tryPost([&] {
        profileSaved.release();
        return true;
    }));
    QVERIFY2(profileSaved.tryAcquire(1, 2000), "A slow export destination held the profile writer");
    if (destroyObserver) {
        reader.reset();
        QVERIFY(exporter->writing());
        QCOMPARE(replies, 0);
        gate->released = true;
        QTRY_VERIFY(!exporter->writing());
    } else {
        gate->released = true;
        mainthread::AllowBlocking allow("destroying the export operation after closing input");
        exporter.reset();
    }
    QCoreApplication::processEvents();
    QCOMPARE(replies, 0);
    QFile file(directory.filePath("book.zip"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("archive"));
}

void ReaderLifecycleTests::annotationExportHandoff_data()
{
    QTest::addColumn<QString>("boundary");
    for (const auto *boundary :
         { "usb", "shutdown", "close", "close-timeout", "revoke", "cancel", "failure" })
        QTest::newRow(boundary) << QString::fromLatin1(boundary);
}

void ReaderLifecycleTests::annotationExportHandoff()
{
    QFETCH(QString, boundary);

    struct Gate
    {
        std::atomic_bool entered{ false }, released{ false };
    };

    const auto gate = std::make_shared<Gate>();
    auto paths = testPaths();
    const auto directory = paths.directory + "/exports";
    AnnotationExporter *exporter = nullptr;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.annotationExporter = [&](QWidget *reader) {
            auto operation = reader::directoryAnnotationExporter(
                    reader, directory,
                    [gate, fail = boundary == "failure"](const QUrl &url, const QByteArray &bytes) {
                        gate->entered = true;
                        while (!gate->released)
                            QThread::msleep(1);
                        return !fail && platform::writeLocalExport(url, bytes);
                    });
            exporter = operation.get();
            return operation;
        };
    };
    CloseHost cleanup{ host };

    // Release the worker before any failed assertion closes the reader.
    struct Release
    {
        std::shared_ptr<Gate> gate;

        ~Release() { gate->released = true; }
    } release{ gate };

    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(exporter);
    int replies = 0;
    AnnotationExportStatus outcome = AnnotationExportStatus::Unsupported;
    exporter->start({ "book.zip", "Book", "HTML", [] { return QByteArray("archive"); },
                      [] { return true; }, [] { return true; } },
                    [&](AnnotationExportResult result) {
                        ++replies;
                        outcome = result.status;
                    });
    auto *confirm = host.window()->findChild<QPushButton *>("annotationExportConfirm");
    QVERIFY(confirm);
    confirm->click();
    QTRY_VERIFY(gate->entered.load());
    QVERIFY(exporter->writing());
    QVERIFY(host.window()->pendingStorageSave());
    QVERIFY(!host.window()->flushBeforeStandby());
    const int page = host.session()->page();
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->page() != page);
    QCOMPARE(replies, 0);
    int handoffs = 0;
    if (boundary == "usb")
        host.window()->prepareUsb([&] { ++handoffs; });
    else if (boundary == "shutdown")
        host.window()->prepareShutdown([&] { ++handoffs; });
    else if (boundary == "close" || boundary == "close-timeout")
        host.window()->close();
    else if (boundary == "revoke") {
        host.window()->revokeNativeReading();
        host.window()->finishStorageSave([&](bool) { ++handoffs; }, false);
    } else if (boundary == "cancel")
        exporter->cancel();
    QCoreApplication::processEvents();
    QCOMPARE(handoffs, 0);
    QCOMPARE(closed.count(), 0);
    if (boundary == "close-timeout") {
        // Export is still blocking the first close checkpoint.
        QTRY_VERIFY_WITH_TIMEOUT(host.window()->findChild<QWidget *>("closeSaveError"), 10000);
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
    }
    gate->released = true;
    if (boundary == "close-timeout") {
        QTRY_COMPARE(replies, 1);
        host.window()->findChild<QPushButton *>("closeSaveRetry")->click();
    }
    if (boundary == "close" || boundary == "close-timeout")
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    else {
        QTRY_VERIFY(!exporter->writing());
        if (boundary == "usb" || boundary == "shutdown" || boundary == "revoke")
            QTRY_COMPARE(handoffs, 1);
    }
    QCOMPARE(replies, boundary == "cancel" ? 0 : 1);
    if (boundary != "cancel")
        QCOMPARE(outcome,
                 boundary == "failure" ? AnnotationExportStatus::Failed
                                       : AnnotationExportStatus::Saved);
    QFile file(directory + "/book.zip");
    if (boundary == "failure")
        QVERIFY(!file.exists());
    else {
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("archive"));
    }
}
