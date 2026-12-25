#ifdef KOBALT_SCENARIO_PLAYER
#  include "reader_coordinator.h"
#  include "native_lifecycle.h"
#  include "reader_environment.h"
#  include "app/messages/benchmark_message.h"
#  include "app/reader_window.h"
#  include "build_info.h"
#  include "clocks.h"
#  include "diagnostics.h"
#  include "home_sleep_screen.h"
#  include "native_publication.h"
#  include "native_sync_network.h"
#  include "reader_host_services.h"
#  include "reading/reader_session.h"
#  include "reading/rendering_mode.h"
#  include "support/diagnostics.h"
#  include "support/main_thread.h"
#  include "support/qt_compat.h"
#  include "tools/scenario/files.h"
#  include "tools/scenario/player.h"
#  include <QApplication>
#  include <QCryptographicHash>
#  include <QElapsedTimer>
#  include <QFile>
#  include <QFileInfo>
#  include <QJsonArray>
#  include <QJsonDocument>
#  include <QMouseEvent>
#  include <QWindow>
#  include <dlfcn.h>
#  include <utility>

namespace kobalt::nickel {
namespace {
// Nickel's own store sync, for the evaluation player. On firmware 4.46.23836
// and 6.0.279225 the status-bar sync button calls N3SyncManager::sync(). The
// call returns once the sync has started, and Nickel's workers do the rest.
struct NativeSync
{
    QObject *(*instance)() = reinterpret_cast<decltype(instance)>(
            dlsym(RTLD_DEFAULT, "_ZN13N3SyncManager14sharedInstanceEv"));
    void (*sync)(QObject *) = reinterpret_cast<decltype(sync)>(dlsym(RTLD_DEFAULT,
                                                                     "_ZN13N3SyncManager4syncEv"));
    bool (*syncing)(const QObject *) = reinterpret_cast<decltype(syncing)>(
            dlsym(RTLD_DEFAULT, "_ZNK15SyncManagerBase9isSyncingEv"));

    QObject *manager() const { return instance && sync && syncing ? instance() : nullptr; }
};

// The radio calls a scenario uses to start from Wi-Fi off. off() is the call
// that KOSync's release makes after a sync it connected for.
struct NativeRadio
{
    QObject *(*instance)() = reinterpret_cast<decltype(instance)>(
            dlsym(RTLD_DEFAULT, "_ZN15WirelessManager14sharedInstanceEv"));
    void (*off)(QObject *) = reinterpret_cast<decltype(off)>(dlsym(RTLD_DEFAULT,
                                                                   "_ZN15WirelessManager3offEv"));
    bool (*up)(QObject *) = reinterpret_cast<decltype(up)>(dlsym(RTLD_DEFAULT,
                                                                 "_ZNK15WirelessManager2upEv"));

    QObject *manager() const { return instance && off && up ? instance() : nullptr; }
};
} // namespace

void ReaderCoordinator::startScenarios()
{
    const auto path = QString::fromLatin1(configDir) + "/scenarios/scenarios.json";
    if (scenariosStarted || !kobalt::diagnosticsActive() || !QFile::exists(path))
        return;
    scenariosStarted = true;
    QPointer<ReaderCoordinator> guard(this);
    // Let the opening finish its queued work before the first step.
    kobalt::qt::later(2000, this, [guard, path] {
        if (guard)
            guard->runScenarios(path, false);
    });
}

void ReaderCoordinator::runScenarios(const QString &path, bool again)
{
    QFile source(path);
    const auto bytes = source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray();
    const auto file = QJsonDocument::fromJson(bytes).object();
    kobalt::scenario::Options options;
    options.filter = file.value("filter").toString();
    // A check that only needs to see each scenario work can run fewer repetitions.
    if (file.value("repeat_scale").toDouble() > 0)
        options.repeatScale = file.value("repeat_scale").toDouble();
    const auto books = file.value("books").toObject();
    const auto pairId = file.value("pair_id").toString();
    const bool variants = file.value("chapter_variants").toBool();
    // An installed package validates the build: the timings, then the checks.
    // A filter, a paired run and `"checks": false` leave the checks out.
    options.checks = options.filter.isEmpty() && pairId.isEmpty() && !variants
            && file.value("checks").toBool(true);
    if (!pairId.isEmpty() || options.checks) {
        const auto digest = books.value("benchmark").toObject().value("sha256").toString();
        if (!kobalt::scenario::pairedBook(QStringLiteral("/mnt/onboard"), run.filePath, digest)) {
            // Leave any saved results alone. Wait for the packaged book.
            scenariosStarted = false;
            return;
        }
    }
    for (auto it = books.begin(); it != books.end(); ++it)
        if (QFileInfo(it.value().toObject().value("file").toString()).fileName()
            == QFileInfo(run.filePath).fileName())
            options.openBook = it.key();
    // A book entry marked `current` stands for whichever book is open, so
    // that a run can measure a book that is not in the package.
    if (options.openBook.isEmpty())
        for (auto it = books.begin(); it != books.end(); ++it)
            if (it.value().toObject().value("current").toBool())
                options.openBook = it.key();
    // A run that never ended left its journal. Report where it stopped, and
    // let the user decide about a new run: it could stop there every time.
    const auto folder = QString::fromLatin1(configDir) + "/diagnostics";
    const kobalt::BenchmarkTitles titles(file);
    const auto journalPath = kobalt::scenario::Journal::path(folder);
    const auto stopped = kobalt::scenario::Journal::stoppedIn(journalPath);
    if (!again && !stopped.isEmpty()) {
        kobalt::diagnostic("scenario-run-stopped", kobalt::qt::object({ { "scenario", stopped } }));
        kobalt::scenario::saveStoppedReport(scenarioWriter, folder, [](bool) { });
        QPointer<ReaderCoordinator> guard(this);
        const auto startAgain = [guard, path] {
            // Let the reader close the notice first.
            kobalt::qt::later(2000, guard.data(), [guard, path] {
                if (guard)
                    guard->runScenarios(path, true);
            });
        };
        showScenarioNotice(
                kobalt::benchmarkStoppedNotice(stopped, usbPath(folder), titles, startAgain));
        return;
    }
    // Books open from Nickel's library. The host can open the first book again
    // from a copy of its opening request, but no other book.
    kobalt::scenario::Host host;
    const auto openKey = options.openBook;
    host.opens = [this, openKey](const QString &key) { return key == openKey && scenarioOpening; };
    host.open = [this, openKey](const QString &key) {
        if (key != openKey || !scenarioOpening)
            return false;
        auto opening = std::make_shared<std::unique_ptr<NativeOpening>>(scenarioOpening->copy());
        return *opening && begin([opening] { return std::move(*opening); });
    };
    // The player asks for this while no book is open. The next opening
    // then parses and lays out the book again.
    host.forget = [this](const QString &) {
        // The closed book stays in memory for a quick return. A cold opening
        // must not reuse it.
        run.session.reset();
        return kobalt::scenario::clearCaches(scenarioWriter, environment_.paths);
    };
    // USB and power-off close the reader. Remember that, because USB can end
    // before the player looks. The player asks for the reader all the time.
    bool closing = false;
    options.closing = [this, &closing] {
        closing = closing || lifecycle->storageBlocked() || lifecycle->shuttingDown();
        return closing;
    };
    host.reader = [this, closed = options.closing]() -> QWidget * {
        closed();
        return run.reader.data();
    };
    host.busy = [this] {
        return run.reader
                && (run.reader->automation().busy()
                    || run.reader->property("eval_sleep_cover_pending").toBool());
    };
    host.idle = [this] { return idle(); };
    host.wifiControl = [] { return NativeSyncNetwork::canTurnOff(); };
    host.nativeSync = [this]() -> QString {
        static const NativeSync native;
        auto *manager = native.manager();
        if (!manager)
            return QStringLiteral("this firmware has no N3SyncManager::sync()");
        QElapsedTimer call;
        call.start();
        native.sync(manager);
        const double callMs = call.nsecsElapsed() / 1e6;
        const bool started = native.syncing(manager);
        kobalt::diagnostic("native-sync-start",
                           kobalt::qt::object({ { "call_ms", callMs }, { "syncing", started } }),
                           false);
        if (!started)
            return QStringLiteral("Nickel did not start a sync");
        // Log the end, so samples can be matched to the sync they overlap.
        // The Wi-Fi power saver reads isSyncing() on this thread too.
        auto *poll = new QTimer(this);
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        connect(poll, &QTimer::timeout, this, [poll, elapsed] {
            auto *current = native.manager();
            const bool running = current && native.syncing(current);
            if (running && elapsed->elapsed() < 600000)
                return;
            poll->stop();
            poll->deleteLater();
            kobalt::diagnostic("native-sync-end",
                               kobalt::qt::object({ { "elapsed_ms", elapsed->nsecsElapsed() / 1e6 },
                                                    { "ended", !running } }),
                               false);
        });
        poll->start(100);
        return {};
    };
    host.nativeSyncing = [] {
        static const NativeSync native;
        auto *manager = native.manager();
        return manager && native.syncing(manager);
    };
    host.wifiOff = []() -> QString {
        static const NativeRadio radio;
        auto *manager = radio.manager();
        if (!manager)
            return QStringLiteral("this firmware has no WirelessManager::off()");
        // Its own name, so this harness call neither uses up the one-time
        // main-thread report for KOSync's wifi-off nor looks like it in the log.
        mainthread::AllowBlocking allow("scenario wifi step");
        mainthread::BlockingOperation wait("scenario-wifi-off");
        radio.off(manager);
        return {};
    };
    host.wifiUp = [] {
        static const NativeRadio radio;
        auto *manager = radio.manager();
        return manager && radio.up(manager);
    };
    host.realMilliseconds = nickel::bootTimeClock();
    // Nickel asks canSuspend before each standby, so a refusal keeps the
    // device awake. A kernel wake lock does not work here: Nickel reads
    // wakeup_count on the GUI thread before it suspends, and that read waits
    // while a lock is held, which freezes the reader and the run with it.
    host.keepAwake = [](bool awake) { NativeLifecycle::holdAwake(awake); };
    host.sleepPersistence = [this](const QJsonObject &request) {
        auto &options = *scenarioSleep;
        const auto action = request.value("action").toString();
        if (request.isEmpty()) {
            homeSleep->finishSave();
            options = {};
            return QJsonObject();
        }
        const auto error = [](const QString &message) {
            return qt::object({ { "error", message } });
        };
        if (action == "configure") {
            homeSleep->takeSaveMeasurement();
            const auto mode = request.value("mode").toString();
            if (mode != "stock" && mode != "page" && mode != "cover")
                return error("invalid sleep persistence configuration");
            options.mode = mode == "stock" ? sleep::Mode::Stock
                    : mode == "cover"      ? sleep::Mode::Cover
                                           : sleep::Mode::Page;
            options.active = true;
            return QJsonObject();
        }
        if (action == "drain") {
            auto result = homeSleep->takeSaveMeasurement();
            result["mode"] = options.active ? sleep::value(options.mode) : QString();
            if ((!options.active || options.mode != sleep::Mode::Stock)
                && !result.value("saved").toBool() && !result.contains("error"))
                result["error"] = QStringLiteral("the close did not persist a sleep snapshot");
            return result;
        }
        if (options.active && options.mode == sleep::Mode::Cover
            && (!run.reader || !run.reader->property("eval_sleep_cover_ready").toBool()))
            return error("the cover did not decode; refusing to measure a fallback page");
        if (action == "ready")
            return QJsonObject();
        return error("unknown sleep benchmark action");
    };
    host.dictionary = [] {
        const auto services = readerHostServices();
        const auto dictionary =
                services.integrations.dictionary ? services.integrations.dictionary() : nullptr;
        return dictionary && !dictionary->choices().isEmpty();
    };
    host.light = [] {
        const auto services = readerHostServices();
        return services.hardware.lightAvailable && services.hardware.lightAvailable();
    };
    host.rotation = [] { return true; };
    host.sleepScreens = [] { return true; };
    host.locate = [](QWidget *widget, const QPoint &point) -> QPair<QWindow *, QPointF> {
        auto *window = widget->window();
        return { window->windowHandle(), QPointF(widget->mapTo(window, point)) };
    };
    // Kobalt's touch filter takes a spontaneous mouse press in its windows as
    // a sign that Qt synthesizes mouse events, and stops translating touch.
    // Send the presses to the widget under the point instead.
    host.press = [](QWidget *widget, const QPoint &point, bool press) {
        static QPointer<QWidget> pressed;
        QWidget *target = press ? nullptr : pressed.data();
        if (!target) {
            target = widget->childAt(point);
            if (!target)
                target = widget;
        }
        pressed = press ? target : nullptr;
        const QPoint local = target == widget ? point : target->mapFrom(widget, point);
        QMouseEvent event(press ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease,
                          QPointF(local), QPointF(widget->mapToGlobal(point)), Qt::LeftButton,
                          press ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };
    scenariosPlaying = true;
    kobalt::diagnostic(
            "scenario-run-start",
            kobalt::qt::object({ { "scenarios", file.value("scenarios").toArray().size() } }),
            false);
    // With `chapter_variants`, every scenario runs twice: with the book
    // opened as a whole, then in chapter mode. The first scenario of a run
    // must open the book again, so that the choice applies.
    // The profile is chosen on startup. A new suite can arrive over USB before
    // a restart. Never play a paired run on the reader's own profile.
    const bool isolated = environment_.paths.directory
            == kobalt::scenario::profileDirectory(QString::fromLatin1(configDir));
    const bool canRun =
            (isolated
             || (!file.value("isolated_profile").toBool() && pairId.isEmpty() && !options.checks))
            && (pairId.isEmpty() || openKey == QLatin1String("benchmark"));
    auto header = kobalt::qt::object({ { "kind", "kobalt-device-run" },
                                       { "target", QString("qt%1").arg(QT_VERSION >> 16) },
                                       { "version", QString::fromLatin1(KOBALT_VERSION) },
                                       { "qt", QString::fromLatin1(qVersion()) } });
    header["commit"] = QString::fromLatin1(kobaltCommit);
    header["modified"] = bool(KOBALT_COMMIT_MODIFIED);
    header["book"] = openKey;
    header["isolated_profile"] = isolated;
    header["pair_id"] = pairId;
    header["suite_sha256"] = QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    QFile version("/mnt/onboard/.kobo/version");
    if (version.open(QIODevice::ReadOnly)) {
        const auto device = kobalt::nickel::diagnosticDeviceFields(version.read(512));
        for (auto it = device.begin(); it != device.end(); ++it)
            header[it.key()] = it.value();
    }
    std::unique_ptr<kobalt::scenario::Journal> journal;
    if (canRun) {
        journal = std::make_unique<kobalt::scenario::Journal>(journalPath, header);
        options.started = [&](const QString &id) { journal->started(id); };
        options.finished = [&](const QJsonObject &result) { journal->finished(result); };
    }
    QVector<QJsonObject> results;
    QElapsedTimer duration;
    duration.start();
    for (int pass = 0; canRun && pass < (variants ? 2 : 1); ++pass) {
        if (variants)
            kobalt::renderingMode::setOverride(pass);
        for (auto result : kobalt::scenario::run(file, host, options)) {
            if (variants) {
                const QString variant = QString::fromLatin1(pass ? "chapter" : "whole-book");
                result["variant"] = variant;
                result["id"] = result.value("id").toString() + QLatin1Char('.') + variant;
            }
            results.append(result);
        }
    }
    if (variants)
        kobalt::renderingMode::setOverride(-1);
    if (canRun && options.closing()) {
        // The journal says where the run stopped. The next start shows it, with
        // an empty scratch profile for a new run.
        return;
    }
    header["duration_ms"] = duration.nsecsElapsed() / 1e6;
    header["result_count"] = results.size();
    header["outcomes"] = kobalt::scenario::outcomes(results);
    // One line per scenario, kept apart from the rotating event log.
    QPointer<ReaderCoordinator> guard(this);
    kobalt::scenario::saveResults(
            scenarioWriter, folder + "/scenarios.jsonl", header, results,
            [guard, results, folder, titles](bool saved) {
                if (!guard)
                    return;
                kobalt::diagnostic(
                        "scenario-run-end",
                        kobalt::qt::object({ { "results", results.size() }, { "saved", saved } }));
                // Tell whoever started the run that it ended.
                guard->showScenarioNotice(
                        kobalt::benchmarkNotice(results, saved, usbPath(folder), titles));
            });
}

void ReaderCoordinator::showScenarioNotice(const kobalt::ReaderNotice &notice)
{
    // When the run lost its reader, the next opening shows the notice instead.
    if (!run.reader || !run.reader->showNotice(notice))
        pendingNotice = notice;
}
} // namespace kobalt::nickel
#endif
