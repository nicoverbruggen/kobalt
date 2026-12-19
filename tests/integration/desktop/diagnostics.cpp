#include "suite.h"

#include "fixture.h"
#include <QCryptographicHash>
#include <cstdio>

using namespace desktop_tests;

void DesktopTests::diagnostics()
{
    // Capture native stdout/stderr too: Qt's message handler does not see
    // libpng errors or CREngine's direct printf diagnostics.
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(),
                { "startup", "libraryOnboarding", "reading:0-light", "errors", "features" });
    // Leave time to kill and reap the child before the CMake parent's limit.
    const bool finished = child.waitForFinished(90000);
    if (!finished) {
        child.kill();
        child.waitForFinished();
    }
    const auto errors = child.readAllStandardError();
    // The test checks stderr too. Forward it so the guard sees child violations.
    if (qEnvironmentVariableIsSet("KOBALT_GUARD_EVIDENCE"))
        std::fwrite(errors.constData(), 1, errors.size(), stderr);
    const auto output = child.readAllStandardOutput() + errors;
    QVERIFY2(finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
             output.constData());
    QVERIFY2(!output.contains("libpng error:"), output.constData());
    QVERIFY2(!output.contains("CRE WARNING:"), output.constData());
    QVERIFY2(!output.contains("styles re-init needed"), output.constData());
}

void DesktopTests::storageDiagnostics()
{
    // ldomDocument unregisters its fonts on destruction, even when empty.
    struct Fonts
    {
        bool owned = !fontMan;

        ~Fonts()
        {
            if (owned)
                ShutdownFontManager();
        }
    } fonts;

    if (fonts.owned)
        QVERIFY(InitFontManager(lString8()));

    class Storage final : public ldomDataStorageManager
    {
    public:
        Storage(ldomDocument &document, lUInt32 limit)
            : ldomDataStorageManager(&document, 't', limit, 65536)
        {
        }

        bool warned() const { return _maxSizeReachedWarned; }
    };

    ldomDocument document;
    Storage normal(document, 1024 * 1024);
    const auto address = normal.allocText(16, 0, lString8("A stored paragraph"));
    normal.compact(0xFFFFFF);
    QVERIFY(!normal.warned());
    QCOMPARE(QByteArray(normal.getText(address).c_str()), QByteArray("A stored paragraph"));
    // Actual pressure still warns, even after a deliberate compaction.
    Storage limited(document, 1);
    limited.compact(0xFFFFFF);
    QVERIFY(!limited.warned());
    limited.allocText(16, 0, lString8("A stored paragraph"));
    QVERIFY(limited.getUncompressedSize() > 1);
    limited.compact(0);
    QVERIFY(limited.warned());
}

void DesktopTests::scenarioCacheRemoval()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    kobalt::storage::Paths paths;
    paths.directory = directory.path();
    QVERIFY(QDir().mkpath(paths.documentCache()));
    const auto retiredInspection = directory.filePath("cache/reopen-layout.json");
    QVERIFY(QDir().mkpath(QFileInfo(retiredInspection).absolutePath()));
    QFile layout(retiredInspection);
    QVERIFY(layout.open(QIODevice::WriteOnly));
    layout.close();

    QSemaphore release;
    kobalt::storage::RecordWriter writer(kobalt::storage::RecordWriter::Delivery::All);
    QVERIFY(writer.tryPost([&] { return release.tryAcquire(1, 5000); }));
    QObject context;
    bool processed = false;
    QTimer::singleShot(0, &context, [&] {
        processed =
                QFileInfo::exists(paths.documentCache()) && QFileInfo::exists(retiredInspection);
        release.release();
    });
    const bool cleared = kobalt::scenario::clearCaches(writer, paths);
    release.release();
    QVERIFY2(processed, "The application thread could not process events before cache removal");
    QVERIFY(cleared);
    QVERIFY(!QFileInfo::exists(paths.documentCache()));
    QVERIFY(QFileInfo::exists(retiredInspection));
    QVERIFY(kobalt::scenario::clearCaches(writer, paths));
    QFile unexpected(paths.documentCache());
    QVERIFY(unexpected.open(QIODevice::WriteOnly));
    unexpected.close();
    QVERIFY(!kobalt::scenario::clearCaches(writer, paths));
    QVERIFY(QFileInfo::exists(unexpected.fileName()));
}

void DesktopTests::scenarioResultFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(QDir().mkpath(directory.filePath("scenarios")));
    const auto selectProfile = [&](const QByteArray &catalog, const QString &expected) {
        QFile input(directory.filePath("scenarios/scenarios.json"));
        QVERIFY(input.open(QIODevice::WriteOnly));
        QCOMPARE(input.write(catalog), catalog.size());
        input.close();
        QCOMPARE(kobalt::scenario::checkProfile(directory.path()), expected);
    };
    const auto name = QStringLiteral("kobalt-benchmark.kepub.epub");
    QVERIFY(QDir().mkpath(directory.filePath("kobalt-eval")));
    QFile book(directory.filePath("kobalt-eval/" + name));
    QVERIFY(book.open(QIODevice::WriteOnly));
    QCOMPARE(book.write("fixture"), qint64(7));
    book.close();
    const auto digest = QString::fromLatin1(
            QCryptographicHash::hash("fixture", QCryptographicHash::Sha256).toHex());
    QVERIFY(kobalt::scenario::pairedBook(directory.path(), book.fileName(), digest));
    QVERIFY(!kobalt::scenario::pairedBook(directory.path(), book.fileName(), "wrong"));
    QVERIFY(book.copy(directory.filePath(name)));
    QVERIFY(!kobalt::scenario::pairedBook(directory.path(), directory.filePath(name), digest));

    const auto isolated = directory.filePath("scenarios/profile");
    selectProfile("{}", {});
    selectProfile(R"({"isolated_profile":"true"})", {});
    selectProfile(R"({"isolated_profile":true})", isolated);
    selectProfile(R"({"filter":"check.","isolated_profile":false})", isolated);

    kobalt::storage::RecordWriter writer(kobalt::storage::RecordWriter::Delivery::All);
    QSemaphore release;
    QVERIFY(writer.tryPost([&] { return release.tryAcquire(1, 5000); }));
    const auto path = directory.filePath("scenarios.jsonl");
    const QJsonObject header{ { "kind", "device" } }, result{ { "id", "first" } };
    bool done = false, saved = false;
    kobalt::scenario::saveResults(writer, path, header, { result }, [&](bool success) {
        QCOMPARE(QThread::currentThread(), qApp->thread());
        saved = success;
        done = true;
    });
    const bool wroteBeforeRelease = QFileInfo::exists(path);
    release.release();
    QVERIFY2(!wroteBeforeRelease, "The report was written while its writer was busy");
    QVERIFY2(!done, "The reader thread completed the report write inline");
    QTRY_VERIFY(done);
    QVERIFY(saved);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("{\"kind\":\"device\"}\n{\"id\":\"first\"}\n"));
    done = false;
    kobalt::scenario::saveResults(writer, directory.path(), header, {}, [&](bool success) {
        saved = success;
        done = true;
    });
    QTRY_VERIFY(done);
    QVERIFY(!saved);
}

// Opening and closing a book write "reader-shown" and "book-close" with
// stages that fit inside their totals.
void DesktopTests::timingEvents()
{
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path(), false);
    QMutex mutex;
    QVector<QJsonObject> events;
    kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
        QMutexLocker lock(&mutex);
        events.append(event);
    });
    const auto stop = qScopeGuard([] {
        kobalt::setDiagnosticObserver({});
        kobalt::pauseDiagnostics(true);
    });
    const auto find = [&](const char *name) {
        QMutexLocker lock(&mutex);
        for (const auto &event : events)
            if (event.value("event").toString() == QLatin1String(name))
                return event;
        return QJsonObject();
    };
    const auto sum = [](const QJsonObject &event, std::initializer_list<const char *> stages) {
        double total = 0;
        for (const auto *stage : stages)
            total += event.value(QLatin1String(stage)).toDouble();
        return total;
    };
    {
        Fixture fixture;
        fixture.window.openBook(book);
        QTRY_VERIFY_WITH_TIMEOUT(!find("reader-shown").isEmpty(), 30000);
        QVERIFY(!fixture.window.readerWindow()->openingDiagnostics);
        QTRY_VERIFY_WITH_TIMEOUT(find("chapter-count").value("ready").toBool(), 10000);
        QVERIFY(!find("chapter-count").value("main_thread").toBool());
        // Check the log without closing the reader or forcing a flush.
        const auto logged = [&] {
            QFile file(logs.filePath("events.jsonl"));
            return file.open(QIODevice::ReadOnly) && file.readAll().contains("reader-shown");
        };
        QTRY_VERIFY_WITH_TIMEOUT(logged(), 3000);
        const auto shown = find("reader-shown");
        QCOMPARE(shown.value("book_page").toInt(), 1);
        QVERIFY(shown.value("book_pages").toInt() > 0);
        QVERIFY(shown.value("estimated").isBool());
        QCOMPARE(shown.value("panel_preparation").toString(), QStringLiteral("upfront"));
        QStringList attached;
        {
            QMutexLocker lock(&mutex);
            for (const auto &event : events) {
                if (event.value("event") == "reader-shown")
                    break;
                QVERIFY(event.value("event") != "chapter-count");
                const auto operation = event.value("operation").toString();
                if (event.value("event") == "operation-end"
                    && operation.startsWith("reader-panel-"))
                    attached.append(operation);
            }
        }
        const QStringList expected{ "reader-panel-dictionary", "reader-panel-link",
                                    "reader-panel-search",     "reader-panel-image",
                                    "reader-panel-stats",      "reader-panel-choices",
                                    "reader-panel-bookmarks",  "reader-panel-annotation" };
        QCOMPARE(attached, expected);
        QCOMPARE(shown.value("panels_built").toInt(), int(expected.size()));
        for (const auto *field :
             { "engine_ms", "window_ms", "wait_ms", "build_ms", "build_reading_page_ms",
               "build_kosync_ms", "build_panels_ms", "theme_ms", "show_ms", "total_ms" })
            QVERIFY2(shown.value(QLatin1String(field)).isDouble(), field);
        const double parts = sum(shown, { "engine_ms", "window_ms", "wait_ms", "show_ms" });
        const double total = shown.value("total_ms").toDouble();
        qInfo() << "reader-shown" << shown;
        QVERIFY2(parts <= total + 1 && parts >= total * 0.9,
                 "The opening stages do not fit its total");
        QVERIFY(sum(shown,
                    { "build_reading_page_ms", "build_toolbar_ms", "build_bottom_controls_ms",
                      "build_menu_ms", "build_overlays_ms", "build_panels_ms", "build_kosync_ms",
                      "build_notices_ms" })
                        <= shown.value("build_ms").toDouble()
                && shown.value("build_ms").toDouble() <= shown.value("window_ms").toDouble());
        QTest::keyClick(&fixture.window, Qt::Key_PageDown);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        fixture.window.readerWindow()->close();
        QTRY_VERIFY_WITH_TIMEOUT(!find("book-close").isEmpty(), 30000);
        const auto closed = find("book-close");
        qInfo() << "book-close" << closed;
        for (const auto *field :
             { "checkpoint_ms", "native_ms", "session_ms", "sync_ms", "total_ms" })
            QVERIFY2(closed.value(QLatin1String(field)).isDouble(), field);
        QVERIFY(closed.value("sync_ms").toDouble() <= closed.value("total_ms").toDouble());
    }
}
