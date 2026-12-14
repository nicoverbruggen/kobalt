#include "support/main_thread.h"
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "storage/record_writer.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QTemporaryDir>
#include <QProcess>
#include <QCoreApplication>
#include <QJsonObject>
#include <QStringList>
#include <cstdio>
#include <thread>
#include "check.h"

using namespace kobalt;

// The engine worker has its own stack size. Two mebibytes do not fit the default stack of a
// secondary thread on macOS.
static void checkEngineWorkerStack()
{
    char last = 0;
    qt::invoke(
            engineWorker(),
            [&] {
                volatile char block[2 * 1024 * 1024];
                for (size_t offset = 0; offset < sizeof(block); offset += 4096)
                    block[offset] = char(offset >> 12);
                last = block[sizeof(block) - 4096];
            },
            Qt::BlockingQueuedConnection);
    require(last == char((2 * 1024 * 1024 - 4096) >> 12),
            "The engine worker could not use two mebibytes of stack");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--violate")) {
        mainthread::Interaction screen([] { return true; });
        mainthread::blocking("test-wait");
        return 0;
    }
    for (const auto *mode : { "0", "trace", "1" }) {
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("KOBALT_GUARD_EVIDENCE", "1");
        env.insert("KOBALT_STRICT_MAIN_THREAD", mode);
        child.setProcessEnvironment(env);
        child.start(app.applicationFilePath(), { "--violate" });
        require(child.waitForFinished(10000), "Guard child did not finish");
        const auto output = child.readAllStandardError();
        require(output.contains("KOBALT-GUARD-v1 ready")
                        && output.contains("KOBALT-GUARD-v1 violation test-wait"),
                "Enforcement suppressed guard evidence");
        const bool passed = child.exitStatus() == QProcess::NormalExit && !child.exitCode();
        require(passed == (QByteArray(mode) != "1"), "Live enforcement used the wrong policy");
    }
    checkEngineWorkerStack();
    QTemporaryDir logs;
    initializeDiagnostics(logs.path(), false);
    QJsonObject allowedWait;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() == "main-thread-wait"
            && event.value("operation").toString() == "record-writer-write")
            allowedWait = event;
    });
    QStringList violations;
    mainthread::setViolationHandler(
            [&](const char *operation) { violations.append(QString::fromLatin1(operation)); });
    storage::RecordWriter writer;
    const auto write = [&] { return writer.writeNow([] { return true; }); };

    require(write() && violations.isEmpty(),
            "A main-thread write without an interactive screen was reported");
    {
        bool reading = false;
        mainthread::Interaction screen([&] { return reading; });
        require(write() && violations.isEmpty(), "A screen that takes no input reported a write");
        reading = true;
        require(mainthread::interactive(), "A screen that takes input was not interactive");
        require(write() && violations == QStringList{ "record-writer-write" },
                "A main-thread write during input was not reported");
        violations.clear();
        {
            mainthread::AllowBlocking allow("the test waits deliberately");
            require(!mainthread::interactive() && write() && violations.isEmpty(),
                    "A deliberate wait was reported");
        }
        require(allowedWait.value("allowance").toString() == "the test waits deliberately"
                        && allowedWait.value("elapsed_ms").toDouble(-1) >= 0,
                "Allowed operation lost its name, reason or duration");
        require(mainthread::interactive(), "Closing a deliberate wait did not restore the check");
        bool written = false;
        std::thread worker([&] { written = write(); });
        worker.join();
        require(written && violations.isEmpty(), "A write on another thread was reported");
        storage::RecordWriter background;
        background.post([] { return true; }, {});
        require(violations.isEmpty(), "Posting a background write was reported");
        background.flush(0);
        require(violations.isEmpty(), "Polling a background write was reported");
        mainthread::AllowBlocking allow("the test drains its writer");
        background.flush();
    }
    require(!mainthread::interactive() && write() && violations.isEmpty(),
            "A destroyed screen still made writes report");

    // The application closes the shared profile when it quits, after its event
    // loop has ended. No input can arrive then, even while a screen still
    // counts as taking input, so the drain is not a violation.
    QTemporaryDir profile;
    require(storage::writeRecord(profile.path(), "quit-check", {}, { { "saved", true } }),
            "The profile was not opened");
    {
        mainthread::Interaction screen([] { return true; });
        // Let a background layout reach its next checkpoint during shutdown.
        // Quit must invalidate its request before waking the engine.
        auto *worker = engineWorkerForIdle();
        engineActivity().pause(true);
        bool yielded = false;
        QMetaObject::invokeMethod(
                worker,
                [&] {
                    const auto requests = engineWorkRequests();
                    QMetaObject::invokeMethod(&app, "quit", Qt::QueuedConnection);
                    engineActivity().enter();
                    yielded = engineWorkRequests() != requests;
                    engineActivity().leave();
                },
                Qt::QueuedConnection);
        app.exec();
        require(yielded, "Application quit did not interrupt background engine work");
        require(violations.isEmpty(), "Waiting for storage or the engine at quit was reported");
    }
    require(storage::readRecord(profile.path(), "quit-check", {}).object.value("saved").toBool(),
            "The record was lost when the application quit");
    storage::closeProfile();
    mainthread::setViolationHandler({});
    setDiagnosticObserver({});
    flushDiagnostics();
    std::puts(
            "PASS: main-thread blocking reports, deliberate waits, other threads, screen lifetime "
            "and quit");
}
