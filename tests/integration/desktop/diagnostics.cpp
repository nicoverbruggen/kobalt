#include "suite.h"

#include "fixture.h"
#include "tools/scenario/player.h"
#include <QCryptographicHash>
#include <QJsonArray>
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
    // The default run must never touch the reader's own profile.
    selectProfile("{}", isolated);
    QVERIFY(QFileInfo(isolated).isDir());
    // A run that stopped can leave settings behind. The next start removes them.
    QFile old(isolated + "/old");
    QVERIFY(old.open(QIODevice::WriteOnly));
    old.close();
    // A read-only profile still exists after cleanup fails. Do not reuse it.
    const auto permissions = QFile::permissions(isolated);
    QVERIFY(QFile::setPermissions(isolated, QFile::ReadOwner | QFile::ExeOwner));
    if (!QFileInfo(isolated).isWritable())
        selectProfile("{}", {});
    QVERIFY(QFile::setPermissions(isolated, permissions));
    selectProfile("{}", isolated);
    QVERIFY(!old.exists());
    selectProfile(R"({"filter":"reading."})", {});
    selectProfile(R"({"filter":"reading.","isolated_profile":"true"})", {});
    selectProfile(R"({"isolated_profile":true})", isolated);
    selectProfile(R"({"filter":"check.","isolated_profile":false})", isolated);
    // Every filter that selects a check, as the player matches it.
    const auto filtered = [](const char *filter) {
        return QByteArray(R"({"filter":")") + filter + R"(","scenarios":[
            {"id":"page.turn","kind":"e2e"},
            {"id":"check.search","kind":"check","opt_in":true},
            {"id":"reading.state","kind":"check"}]})";
    };
    for (const auto *filter : { "check", "c", "check.search", "check.search.more",
                                "page.turn,check.search", "reading.", "reading.state" })
        selectProfile(filtered(filter), isolated);
    for (const auto *filter : { "page.", "page.turn", "page.turn," })
        selectProfile(filtered(filter), {});
    // These timings save settings or a reading position before cleanup.
    QFile catalog(QStringLiteral(KOBALT_SCENARIOS));
    QVERIFY(catalog.open(QIODevice::ReadOnly));
    auto timings = QJsonDocument::fromJson(catalog.readAll()).object();
    for (const auto *filter :
         { "settings.dark-mode", "settings.text-size", "settings.", "reflow.font-size",
           "page.turn,settings.dark-mode", "long-chapter.jump" }) {
        timings["filter"] = filter;
        selectProfile(QJsonDocument(timings).toJson(), isolated);
    }
    timings["filter"] = "page.turn";
    selectProfile(QJsonDocument(timings).toJson(), {});
    // A file in the way stands for a profile that cannot be created.
    QVERIFY(QDir(isolated).removeRecursively());
    QFile blocked(isolated);
    QVERIFY(blocked.open(QIODevice::WriteOnly));
    blocked.close();
    for (const auto *filter : { "check", "check.", "page.turn,check.search" })
        selectProfile(filtered(filter), {});
    selectProfile("{}", {});
    QVERIFY(blocked.remove());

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
    QFile report(directory.filePath("validation-report.json"));
    QVERIFY(report.open(QIODevice::ReadOnly));
    QCOMPARE(QJsonDocument::fromJson(report.readAll()).object(),
             (QJsonObject{ { "run", header }, { "results", QJsonArray{ result } } }));
    done = false;
    kobalt::scenario::saveResults(writer, directory.path(), header, {}, [&](bool success) {
        saved = success;
        done = true;
    });
    QTRY_VERIFY(done);
    QVERIFY(!saved);
}

// A run that never ended names the scenario it stopped in, also after a cut-off
// line. A finished run leaves no journal behind.
void DesktopTests::scenarioJournal()
{
    using kobalt::scenario::Journal;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = Journal::path(directory.path());
    QVERIFY(Journal::stoppedIn(path).isEmpty());
    kobalt::storage::RecordWriter writer(kobalt::storage::RecordWriter::Delivery::All);
    auto journal = std::make_unique<Journal>(
            writer, path, QJsonObject{ { "kind", "kobalt-device-run" }, { "commit", "abc" } });
    QTRY_COMPARE(Journal::stoppedIn(path), QString("run"));
    QVERIFY(journal->started("page.turn"));
    // The line is on the disk before the scenario starts.
    QCOMPARE(Journal::stoppedIn(path), QString("page.turn"));
    journal->finished({ { "id", "page.turn" }, { "status", "completed" } });
    QTRY_COMPARE(Journal::stoppedIn(path), QString("run"));
    bool done = false;
    kobalt::scenario::saveStoppedReport(writer, directory.path(), [&](bool ok) { done = ok; });
    QTRY_VERIFY(done);
    QFile stored(directory.filePath("validation-report.json"));
    QVERIFY(stored.open(QIODevice::ReadOnly));
    const auto between = QJsonDocument::fromJson(stored.readAll()).object();
    stored.close();
    QCOMPARE(between.value("run").toObject().value("stopped_in").toString(), QString("run"));
    QCOMPARE(between.value("results").toArray().last().toObject().value("status").toString(),
             QString("failed"));
    QVERIFY(journal->started("check.search"));
    QCOMPARE(Journal::stoppedIn(path), QString("check.search"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll().count('\n'), 4);
    file.close();
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
    QVERIFY(file.write("{\"id\":\"check.sea") > 0);
    file.close();
    QCOMPARE(Journal::stoppedIn(path), QString("check.search"));
    journal.reset();
    done = false;
    kobalt::scenario::saveStoppedReport(writer, directory.path(), [&](bool ok) { done = ok; });
    QTRY_VERIFY(done);
    QVERIFY(stored.open(QIODevice::ReadOnly));
    const auto report = QJsonDocument::fromJson(stored.readAll()).object();
    stored.close();
    const auto run = report.value("run").toObject();
    QCOMPARE(run.value("commit").toString(), QString("abc"));
    QCOMPARE(run.value("stopped_in").toString(), QString("check.search"));
    const auto rows = report.value("results").toArray();
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows[1].toObject().value("status").toString(), QString("failed"));
    // Saved results replace the journal.
    done = false;
    kobalt::scenario::saveResults(writer, directory.filePath("scenarios.jsonl"), {}, {},
                                  [&](bool ok) { done = ok; });
    QTRY_VERIFY(done);
    QVERIFY(!QFileInfo::exists(path));

    // A failed reset, start or result must stop the player before the next
    // action, even if the directory becomes writable again.
    const auto catalog = QJsonDocument::fromJson(R"({"scenarios":[
        {"id":"check.first","kind":"check","steps":[{"forget":"book"}]},
        {"id":"check.second","kind":"check","steps":[{"forget":"book"}]}]})")
                                 .object();
    kobalt::scenario::Host host;
    host.reader = []() -> QWidget * { return nullptr; };
    kobalt::scenario::Options options;
    options.scratchProfile = true;
    options.started = [&](const QString &id) { return journal->started(id); };
    options.finished = [&](const QJsonObject &result) { journal->finished(result); };
    int actions = 0;
    const auto previous = directory.filePath("previous");
    host.forget = [&](const QString &) {
        ++actions;
        return QFile::rename(path, previous);
    };
    const QJsonObject header{ { "kind", "kobalt-device-run" } };
    journal = std::make_unique<Journal>(writer, directory.filePath("missing/journal"), header);
    QVERIFY(!journal->good());
    QVERIFY(kobalt::scenario::run(catalog, host, options).isEmpty());
    QCOMPARE(actions, 0);

    journal = std::make_unique<Journal>(writer, path, header);
    QVERIFY(journal->good());
    QVERIFY(QFile::rename(path, previous));
    QVERIFY(kobalt::scenario::run(catalog, host, options).isEmpty());
    QVERIFY(!journal->good());
    QCOMPARE(actions, 0);
    QVERIFY(QFile::rename(previous, path));

    journal = std::make_unique<Journal>(writer, path, header);
    QCOMPARE(kobalt::scenario::run(catalog, host, options).size(), 1);
    QCOMPARE(actions, 1);
    QVERIFY(!journal->good());
    QVERIFY(QFile::rename(previous, path));
    QVERIFY(!journal->started("check.retry"));
    QCOMPARE(Journal::stoppedIn(path), QString("check.first"));

    // A report that cannot be removed must leave the previous journal intact.
    QVERIFY(QDir().mkdir(stored.fileName()));
    journal = std::make_unique<Journal>(writer, path, header);
    QVERIFY(!journal->good());
    QCOMPARE(Journal::stoppedIn(path), QString("check.first"));
}

// A host that closes ends the run without results for the scenarios it did not
// finish, so that the journal still names the one it interrupted.
void DesktopTests::scenarioClosing()
{
    const auto file = QJsonDocument::fromJson(R"({"scenarios":[
        {"id":"first","kind":"check","steps":[{"wait_ms":1}]},
        {"id":"second","kind":"check","steps":[{"forget":"book"}]},
        {"id":"third","kind":"check","steps":[{"wait_ms":1}]}]})")
                              .object();
    bool closing = false;
    QStringList started, finished;
    kobalt::scenario::Options options;
    options.started = [&](const QString &id) {
        started << id;
        closing = id == "second";
        return true;
    };
    options.finished = [&](const QJsonObject &result) {
        finished << result.value("id").toString();
    };
    options.closing = [&] { return closing; };
    options.scratchProfile = true;
    kobalt::scenario::Host host;
    host.reader = []() -> QWidget * { return nullptr; };
    host.busy = [] { return false; };
    int actions = 0;
    host.forget = [&](const QString &) {
        ++actions;
        return true;
    };
    QCOMPARE(kobalt::scenario::run(file, host, options).size(), 1);
    QCOMPARE(started, QStringList({ "first", "second" }));
    QCOMPARE(finished, QStringList({ "first" }));
    QCOMPARE(actions, 0);

    // USB can also take over during a step, including the close inside a
    // fresh open. Neither a later step nor a teardown may touch storage.
    options.started = {};
    for (const bool fresh : { false, true }) {
        closing = false;
        QWidget reader;
        reader.show();
        host.reader = [&]() -> QWidget * {
            if (reader.isVisible())
                return &reader;
            closing = true;
            return nullptr;
        };
        host.open = [&](const QString &) {
            ++actions;
            return false;
        };
        const auto interrupted =
                QJsonDocument::fromJson(
                        fresh ? R"({"scenarios":[{"id":"open","kind":"check","steps":[{"open":"book","fresh":true}]}]})"
                              : R"({"scenarios":[{"id":"close","kind":"check","steps":[{"close":true},{"forget":"book"}],"teardown":[{"forget":"book"}]}]})")
                        .object();
        QVERIFY(kobalt::scenario::run(interrupted, host, options).isEmpty());
        QVERIFY(closing);
        QCOMPARE(actions, 0);
        QCOMPARE(finished, QStringList({ "first" }));
    }
}

// Leave Settings open on failure. The following timings must still reach their panels.
void DesktopTests::scenarioRecovery()
{
    QFile catalog(QStringLiteral(KOBALT_SCENARIOS));
    QVERIFY(catalog.open(QIODevice::ReadOnly));
    const auto file = QJsonDocument::fromJson(catalog.readAll()).object();
    kobalt::scenario::Options options;
    options.filter = "panel.settings,panel.styling.page-spacing.entry,"
                     "panel.styling.page-spacing.prepared,panel.acknowledgments,panel.licence";
    options.repeatScale = 0.2;
    auto panels = kobalt::scenario::selected(file, options);
    QCOMPARE(panels.size(), 5);
    QCOMPARE(panels.first().value("id").toString(), QString("panel.settings"));
    panels.first()["after"] = QJsonArray{ QJsonObject{ { "press", "missingCloseButton" } } };
    QJsonArray scenarios;
    for (const auto &panel : panels)
        scenarios.append(panel);

    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path(), false);
    kobalt::pauseDiagnostics(false);
    const auto stop = qScopeGuard([] { kobalt::pauseDiagnostics(true); });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    int opens = 0;
    kobalt::scenario::Host host;
    host.reader = [&]() -> QWidget * { return fixture.window.readerWindow(); };
    host.open = [&](const QString &key) {
        const auto path =
                file.value("books").toObject().value(key).toObject().value("file").toString();
        if (path.isEmpty())
            return false;
        ++opens;
        fixture.window.openBook(QStringLiteral(KOBALT_SOURCE_ROOT) + '/' + path);
        return true;
    };
    host.busy = [&] {
        auto *reader = fixture.window.readerWindow();
        return reader && reader->automation().busy();
    };
    host.idle = [&] { return fixture.window.idle(); };
    host.press = [](QWidget *target, const QPoint &point, bool down) {
        if (down)
            QTest::mousePress(target, Qt::LeftButton, {}, point);
        else
            QTest::mouseRelease(target, Qt::LeftButton, {}, point);
    };
    const auto results = kobalt::scenario::run({ { "scenarios", scenarios } }, host, options);
    QCOMPARE(results.size(), panels.size());
    QCOMPARE(results.first().value("status").toString(), QString("failed"));
    QVERIFY(results.first().value("reason").toString().contains("missingCloseButton"));
    QVERIFY(results.first().value("samples").toArray().isEmpty());
    for (const auto &result : results.mid(1)) {
        const auto error = result.value("id").toString() + ": " + result.value("reason").toString();
        QVERIFY2(result.value("status") == "completed", qPrintable(error));
        QCOMPARE(result.value("samples").toArray().size(), 1);
    }
    QCOMPARE(opens, 2);
}

// Without a filter, the checks run only when the host asks for them, and after
// every timed scenario, so that they cannot change a timing.
void DesktopTests::scenarioSelection()
{
    const auto file = QJsonDocument::fromJson(R"({"scenarios":[
        {"id":"page.turn","kind":"e2e"},
        {"id":"check.search","kind":"check","opt_in":true},
        {"id":"reading.open","kind":"e2e","opt_in":true},
        {"id":"memory.peak","kind":"memory"}]})")
                              .object();
    kobalt::scenario::Options options;
    const auto ids = [&] {
        QStringList names;
        for (const auto &scenario : kobalt::scenario::selected(file, options))
            names << scenario.value("id").toString();
        return names.join(' ');
    };
    QCOMPARE(ids(), QString("page.turn memory.peak"));
    options.checks = true;
    QCOMPARE(ids(), QString("page.turn memory.peak check.search"));
    options.filter = "reading.";
    QCOMPARE(ids(), QString("reading.open"));

    QFile catalog(QStringLiteral(KOBALT_SCENARIOS));
    QVERIFY(catalog.open(QIODevice::ReadOnly));
    const auto definitions = QJsonDocument::fromJson(catalog.readAll()).object();

    // Only the jump needs a book with two distant entries in the same chapter.
    options.filter = "long-chapter.jump";
    const auto jump = kobalt::scenario::selected(definitions, options);
    QCOMPARE(jump.size(), 1);
    QCOMPARE(jump.first().value("id").toString(), QString("long-chapter.jump"));
    options.filter.clear();
    QVERIFY(!kobalt::scenario::selected(definitions, options).contains(jump.first()));
    options.filter = "reading.";
    QVERIFY(!kobalt::scenario::selected(definitions, options).contains(jump.first()));

    // The host also emits native-sync-end when its ten-minute deadline expires.
    options.filter = "native-sync.page-turn";
    const auto selected = kobalt::scenario::selected(definitions, options);
    QCOMPARE(selected.size(), 1);
    auto end = selected.first().value("steps").toArray().last().toObject();
    QCOMPARE(end.value("event").toString(), QString("native-sync-end"));
    end["timeout"] = 1;
    const QJsonArray steps{ QJsonObject{ { "native-sync", true } }, end };
    const QJsonArray checks{ QJsonObject{
            { "id", "check.sync" }, { "kind", "check" }, { "steps", steps } } };
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path(), false);
    kobalt::pauseDiagnostics(false);
    const auto stop = qScopeGuard([] { kobalt::pauseDiagnostics(true); });
    options.filter = "check.sync";
    options.scratchProfile = true;
    kobalt::scenario::Host host;
    host.reader = []() -> QWidget * { return nullptr; };
    host.busy = [] { return false; };
    for (bool ended : { true, false }) {
        host.nativeSync = [ended] {
            kobalt::diagnostic("native-sync-end", { { "ended", ended } });
            return QString();
        };
        const auto results = kobalt::scenario::run({ { "scenarios", checks } }, host, options);
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.first().value("status").toString(),
                 ended ? QString("completed") : QString("failed"));
    }
}

// Without the scratch profile, a run that selects a check plays nothing at all.
// The scenario file can change after the reader chose its profile.
void DesktopTests::scenarioScratchProfile()
{
    using namespace kobalt::scenario;
    const auto file = [](const QJsonObject &settings) {
        auto result = QJsonDocument::fromJson(R"({"scenarios":[
            {"id":"page.turn","kind":"e2e","steps":[{"wait_ms":1}]},
            {"id":"settings.change","opt_in":true,"isolated_profile":true,"steps":[{"wait_ms":1}]},
            {"id":"check.search","kind":"check","opt_in":true,"steps":[{"wait_ms":1}]}]})")
                              .object();
        for (auto it = settings.begin(); it != settings.end(); ++it)
            result[it.key()] = it.value();
        return result;
    };
    Host host;
    host.reader = []() -> QWidget * { return nullptr; };
    host.busy = [] { return false; };
    const auto played = [&](const QJsonObject &catalog, bool scratch) {
        QStringList started;
        auto options = fileOptions(catalog);
        options.scratchProfile = scratch;
        options.started = [&](const QString &id) {
            started << id;
            return true;
        };
        run(catalog, host, options);
        return started.join(' ');
    };
    const auto filter = [&](const char *text) { return file({ { "filter", text } }); };
    for (const auto *text : { "check", "check.", "c", "check.search", "check.search," })
        QCOMPARE(played(filter(text), false), QString());
    QCOMPARE(played(filter("check"), true), QString("check.search"));
    QCOMPARE(played(filter("page.turn,check.search"), false), QString());
    QCOMPARE(played(filter("page.turn,check.search"), true), QString("page.turn check.search"));
    QCOMPARE(played(filter("settings."), false), QString());
    QCOMPARE(played(filter("settings."), true), QString("settings.change"));
    QCOMPARE(played(file({}), false), QString());
    QCOMPARE(played(file({ { "pair_id", "pair" } }), false), QString());
    QCOMPARE(played(file({ { "isolated_profile", true }, { "checks", false } }), false), QString());
    // Timings keep working on the reader's own profile.
    QCOMPARE(played(filter("page."), false), QString("page.turn"));

    // The reader started with a file for timings. Then a file with checks arrived.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(QDir().mkpath(directory.filePath("scenarios")));
    QFile saved(directory.filePath("scenarios/scenarios.json"));
    QVERIFY(saved.open(QIODevice::WriteOnly));
    QVERIFY(saved.write(QJsonDocument(filter("page.")).toJson()) > 0);
    saved.close();
    const bool scratch = checkProfile(directory.path()) == profileDirectory(directory.path());
    QVERIFY(!scratch);
    QCOMPARE(played(filter("check"), scratch), QString());
}

// Opening and closing a book write "reader-shown" and "book-close" with
// stages that fit inside their totals.
void DesktopTests::timingEvents()
{
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path(), false);
    kobalt::pauseDiagnostics(false);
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
        // Let the first paint finish its save before moving to an unsaved passage.
        const auto identity = fixture.state().value("book").toString();
        QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave()
                    && storage::readBookState(fixture.paths, identity).object.value("position")
                            == fixture.state().value("position"));
        const auto revision = [&] {
            qint64 value = -1;
            const bool ok =
                    storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
                        QSqlQuery query(db);
                        query.prepare("SELECT revision FROM book_state WHERE identity=?");
                        query.addBindValue(identity);
                        if (!query.exec() || !query.next())
                            return false;
                        value = query.value(0).toLongLong();
                        return true;
                    });
            return ok ? value : -1;
        };
        QTest::keyClick(&fixture.window, Qt::Key_PageDown);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
        const auto beforeClose = fixture.state();
        const auto previous = revision();
        QVERIFY(previous >= 0);
        QVERIFY(storage::readBookState(fixture.paths, identity).object.value("position")
                != beforeClose.value("position"));
        fixture.window.readerWindow()->close();
        QTRY_VERIFY_WITH_TIMEOUT(!find("book-close").isEmpty(), 30000);
        const auto closed = find("book-close");
        qInfo() << "book-close" << closed;
        for (const auto *field :
             { "checkpoint_ms", "native_ms", "session_ms", "sync_ms", "total_ms" })
            QVERIFY2(closed.value(QLatin1String(field)).isDouble(), field);
        QVERIFY(closed.value("sync_ms").toDouble() <= closed.value("total_ms").toDouble());
        // A book without a native bridge saves its final local state without
        // asking the engine for a position that no host will use.
        QVERIFY(find("exit-native-queued").isEmpty());
        QTRY_VERIFY(fixture.window.idle());
        QCOMPARE(revision(), previous + 1);
        const auto saved = storage::readBookState(fixture.paths, identity).object;
        QCOMPARE(saved.value("native_writeback").toString(), QString("local-only"));
        QCOMPARE(saved.value("position"), beforeClose.value("position"));
    }
}
