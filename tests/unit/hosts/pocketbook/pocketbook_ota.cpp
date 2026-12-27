#include "hosts/shared/updates/ota.h"
#include "../../publication/zip_fixture.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <future>
#include <unistd.h>

using namespace kobalt;
using namespace kobalt::readerota;

namespace {
const QString prefix = "applications/kobalt/";

QMap<QString, QByteArray> package(int build)
{
    QMap<QString, QByteArray> files;
    for (const QString &suffix : { QString(), QStringLiteral("-armhf") })
        for (const auto &name :
             { "bin%1/kobalt", "bin%1/qt.conf", "lib%1/libQt6Core.so.6",
               "plugins%1/platforms/libqpocketbook.so", "plugins%1/sqldrivers/libqsqlite.so",
               "plugins%1/tls/libqopensslbackend.so" })
            files[prefix + QString::fromLatin1(name).arg(suffix)] = "payload";
    files[prefix + "assets/manifest.json"] =
            QJsonDocument(QJsonObject{ { "readerOta", "pocketbook-v1" },
                                       { "pocketbookRestart", 1 },
                                       { "version", "v1.2-beta.4" },
                                       { "buildNumber", build } })
                    .toJson();
    files["applications/kobalt.app"] = "unchanged launcher";
    return files;
}

bool prepare(const Installation &app, const QMap<QString, QByteArray> &files, int expected,
             bool badHash = false, const QString &badCrc = {}, bool saved = true,
             const Progress &progress = {})
{
    const auto bytes = test::zipFixture::zip(files, badCrc, true);
    QTemporaryFile archive(app.home.filePath("archive-XXXXXX"));
    require(archive.open() && archive.write(bytes) == bytes.size(), "write fixture");
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    return stage(app, archive,
                 { "v1.2-beta.4", expected, bytes.size(), badHash ? QByteArray("bad") : hash, {} },
                 progress)
            && (!saved || schedule(app, expected));
}

void channels()
{
    const QString hash(64, 'b');
    QJsonObject entry{ { "version", "v1.2-beta.4" },
                       { "size", 123 },
                       { "sha256", hash },
                       { "file", "kobalt-pocketbook-universal-" + hash + ".zip" } };
    Release release;
    const auto check = [&](UpdateChannel channel, int build) {
        const auto json =
                QJsonDocument(QJsonObject{ { "packages", QJsonObject{} }, { "pocketbook", entry } })
                        .toJson();
        return selectRelease(json, channel, build, release);
    };
    require(check(UpdateChannel::Beta, 1) && release.build == 0, "legacy download");
    entry["ota"] = QJsonObject{ { "format", "pocketbook-v1" }, { "buildNumber", 5 } };
    require(check(UpdateChannel::Stable, 1) && release.build == 0, "stable excludes beta");
    require(check(UpdateChannel::Beta, 1) && release.build == 5, "beta release");
    require(check(UpdateChannel::Beta, 5) && !release.build, "same build");
    require(check(UpdateChannel::Nightly, 6) && !release.build, "old build");
    entry["file"] = "https://example.invalid/package.zip";
    require(!check(UpdateChannel::Beta, 1), "foreign origin");
    require(!selectRelease("{}", UpdateChannel::Beta, 1, release), "invalid feed");
    require(fetchFeed(QUrl("http://127.0.0.1/")).isEmpty(), "HTTPS required");
}
} // namespace

// Check PocketBook release selection, interruptions and profile safety across launches.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 4) {
        const Installation installed{ QDir(app.arguments().at(1)), 1,
                                      QString::fromLatin1(argv[2]).toInt(), app.arguments().at(3) };
        QString slot;
        if (installed.installed == -4) {
            const Installation trial{ installed.home, 1, 2, "a" };
            return abortTrial(trial, slot) && slot.isEmpty() && !abortTrial(trial, slot) ? 0 : 1;
        }
        if (installed.installed == -3) {
            const Installation base{ installed.home, 1, 1, {} };
            if (!prepare(base, package(2), 2) || !selectRuntime(base, slot, nullptr, true)
                || slot != "a")
                return 1;
            execl(argv[0], argv[0], argv[1], "-4", "a", nullptr);
            return 1;
        }
        if (installed.installed == -2) {
            if (!prepare({ installed.home, 1, 1, {} }, package(2), 2))
                return 1;
            puts("saving");
            fflush(stdout);
            return getchar() == 'q' ? 0 : 1;
        }
        if (installed.installed == -1) {
            if (!selectRuntime(installed, slot) || slot != installed.slot)
                return 1;
            puts("selected");
            fflush(stdout);
            return getchar() == 'q' ? 0 : 1;
        }
        if (installed.installed == 0)
            return selectRuntime(installed, slot) && slot == installed.slot ? 0 : 1;
        const int next = installed.installed + 1;
        return prepare(installed, package(next), next) && selectRuntime(installed, slot)
                        && slot == installed.slot
                ? 0
                : 1;
    }

    channels();
    QTemporaryDir tmp;
    require(tmp.isValid(), "temporary install");
    const Installation base{ QDir(tmp.path()), 1, 1, {} };
    require(base.home.mkpath("profile"), "profile directory");
    QFile data(base.home.filePath("profile/data"));
    require(data.open(QFile::WriteOnly) && data.write("original") == 8, "profile");
    data.close();
    QString slot;
    require(selectRuntime(base, slot) && slot.isEmpty(), "first run");
    require(confirm(base), "initial profile");
    require(base.home.mkpath(base.directory()), "update directory");
    QFile interrupted(base.directory() + "/state.INTERRUPTED");
    require(interrupted.open(QIODevice::WriteOnly), "interrupted initial journal write");
    interrupted.close();
    require(selectRuntime(base, slot) && slot.isEmpty(), "ignore first temporary journal");
    bool cancelled = false;
    auto *worker = QThread::create([&] {
        QThread::currentThread()->requestInterruption();
        cancelled = !prepare(base, package(2), 2);
    });
    worker->start();
    require(worker->wait(10000) && cancelled, "interrupted staging");
    delete worker;
    require(!prepare(base, package(2), 2, true), "wrong digest");
    require(!prepare(base, package(1), 1), "repeat version");
    require(!prepare(base, package(1), 2), "mismatched manifest");
    require(!prepare(base, package(2), 2, false, prefix + "bin/kobalt"), "broken stream");
    for (const auto &name : { "profile/config", "assets/../../profile", "assets/./book",
                              "BIN/kobalt", "assets/a\\b" }) {
        auto files = package(2);
        files[prefix + name] = "unexpected";
        require(!prepare(base, files, 2), "unsafe member");
    }
    auto files = package(2);
    const auto manifest = prefix + "assets/manifest.json";
    auto metadata = QJsonDocument::fromJson(files.value(manifest)).object();
    metadata.remove("pocketbookRestart");
    files[manifest] = QJsonDocument(metadata).toJson();
    require(!prepare(base, files, 2), "older reader cannot take over this process");
    metadata["pocketbookRestart"] = 1;
    metadata["readerTrial"] = true;
    files[manifest] = QJsonDocument(metadata).toJson();
    require(!prepare(base, files, 2), "normal reader rejects local trial");
    files = package(2);
    files.remove(prefix + "bin-armhf/kobalt");
    require(!prepare(base, files, 2), "second ABI required");
    require(selectRuntime(base, slot) && slot.isEmpty(), "interrupted unpack ignored");

    QFile partialDownload(base.downloadPath());
    require(partialDownload.open(QIODevice::WriteOnly) && partialDownload.write("zip") == 3,
            "interrupted download");
    partialDownload.close();
    require(reclaim(base) && !partialDownload.exists()
                    && !QFileInfo::exists(base.directory() + "/a"),
            "recover space before retry");

    const Release candidate{ "v2", 2, 3, {}, "reader.zip" };
    require(!downloadRelease(base, QUrl("http://example.invalid/"), candidate, {})
                    && !partialDownload.exists(),
            "remove the partial file immediately after a failed transfer");

    const auto payload = package(2);
    qint64 unpacked = 0;
    for (auto i = payload.cbegin(); i != payload.cend(); ++i)
        if (i.key().startsWith(prefix))
            unpacked += i.value().size();
    QList<UpdateStep> steps;
    bool partial = false;
    qint64 previous = 0, previousTotal = 0;
    const auto progress = [&](UpdateStep step, qint64 completed, qint64 total) {
        if (steps.isEmpty() || steps.last() != step) {
            require(previous == previousTotal, "finish the previous phase");
            steps.append(step);
            previous = 0;
        }
        require(completed >= previous && completed <= total, "bounded progress per operation");
        if (step == UpdateStep::Unpack) {
            require(total == unpacked, "exclude USB launcher from payload size");
            partial |= completed > 0 && completed < total;
        }
        previousTotal = total;
        previous = completed;
    };
    require(prepare(base, payload, 2, false, {}, false, progress), "prepared download");
    const QList<UpdateStep> expected{ UpdateStep::Verify, UpdateStep::Unpack, UpdateStep::Install };
    require(partial && steps == expected, "show progress through staging");
    require(selectRuntime(base, slot) && slot.isEmpty()
                    && !selectRuntime(base, slot, nullptr, true),
            "no update after an interrupted or discarded save");
    require(schedule(base, 2) && !schedule(base, 2), "publish a saved update once");
    int selectedBuild = 0;
    require(selectRuntime(base, slot, &selectedBuild, true) && slot == "a" && selectedBuild == 2,
            "writer takes same-process trial");
    require(!selectRuntime(base, slot, nullptr, true), "cannot restart the same trial twice");
    require(!abortTrial({ base.home, 1, 3, "a" }, slot), "cannot abort another build");
    require(abortTrial({ base.home, 1, 2, "a" }, slot) && slot.isEmpty(),
            "recover before promotion");
    require(selectRuntime(base, slot, &selectedBuild) && slot.isEmpty()
                    && selectedBuild == base.installed,
            "ordinary launch after recovery");

    // A reused PID is insufficient to abandon a trial. Only an ordinary
    // launcher can retire a failed candidate belonging to another process.
    require(prepare(base, package(2), 2) && selectRuntime(base, slot, nullptr, true), "new trial");
    QFile owner(base.directory() + "/state");
    require(owner.open(QFile::ReadOnly), "read the claimed trial");
    auto staleClaim = QJsonDocument::fromJson(owner.readAll()).object();
    owner.close();
    staleClaim["boot"] = "previous-boot:42";
    const auto replaced = QJsonDocument(staleClaim).toJson();
    require(owner.open(QFile::WriteOnly) && owner.write(replaced) == replaced.size(),
            "simulate another owner with this PID");
    owner.close();
    require(!abortTrial({ base.home, 1, 2, "a" }, slot), "matching PID alone cannot abort");
    require(owner.open(QFile::ReadOnly) && owner.readAll() == replaced,
            "stale caller leaves journal untouched");
    owner.close();
    require(selectRuntime(base, slot) && slot.isEmpty(), "recover on ordinary launch");

    // A separate writer exits. A candidate process then exits without confirming.
    const auto child = [&](int build, const QString &name) {
        require(QProcess::execute(app.applicationFilePath(),
                                  { tmp.path(), QString::number(build), name })
                        == 0,
                "child selection");
    };
    // A replacement process must still match its original kernel birth time.
    child(-3, {});
    require(selectRuntime(base, slot) && slot.isEmpty() && confirm(base),
            "recover after exec without a second attempt");
    QProcess writer;
    writer.start(app.applicationFilePath(), { tmp.path(), "-2", "" });
    require(writer.waitForReadyRead() && writer.readLine() == "saving\n", "writer still alive");
#ifdef Q_OS_LINUX
    // Existing journals use field 22 from /proc/PID/stat. Compare from a
    // different process while the writer is alive, before it releases the slot.
    QFile original(QStringLiteral("/proc/%1/stat").arg(writer.processId()));
    QFile stateFile(base.directory() + "/state");
    require(original.open(QFile::ReadOnly) && stateFile.open(QFile::ReadOnly), "read writer PID");
    const auto stat = original.read(4096);
    const auto birth = stat.mid(stat.lastIndexOf(')') + 2).split(' ').value(19);
    const auto written = QJsonDocument::fromJson(stateFile.readAll()).object();
    require(!birth.isEmpty()
                    && written["boot"].toString().endsWith(":" + QString::fromLatin1(birth)),
            "journal matches the original Linux process identity");
    stateFile.close();
#endif
    auto reopening = std::async(std::launch::async,
                                [&] { return selectRuntime(base, slot) && slot == "a"; });
    require(reopening.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout,
            "launcher must wait while writer drains");
    writer.write("q");
    require(writer.waitForFinished() && writer.exitCode() == 0 && reopening.get(),
            "select candidate after writer exits");
    QFile journal(base.directory() + "/state");
    require(journal.open(QFile::ReadOnly), "read pending writer");
    auto pending = QJsonDocument::fromJson(journal.readAll()).object();
    journal.close();
    pending["trying"] = 0;
    pending["writer"] = int(app.applicationPid());
    pending["boot"] = "previous-process";
    const auto stale = QJsonDocument(pending).toJson();
    require(journal.open(QFile::WriteOnly) && journal.write(stale) == stale.size(),
            "simulate live unrelated writer PID");
    journal.close();
    child(0, "a");
    require(selectRuntime(base, slot) && slot.isEmpty(), "recover after failed startup");
    child(1, {});
    QProcess first;
    first.start(app.applicationFilePath(), { tmp.path(), "-1", "a" });
    require(first.waitForReadyRead() && first.readLine() == "selected\n", "first launch selected");
    require(selectRuntime(base, slot) && slot == "a", "second launch selects same candidate");
    require(!confirm(base), "stale base cannot open profile during trial");
    const Installation active{ base.home, 1, 2, "a" };
    require(confirm(active) && selectRuntime(base, slot) && slot == "a", "confirmed");
    first.write("q");
    require(first.waitForFinished() && first.exitCode() == 0, "first launch forwarded");
    require(!confirm(base), "stale base rejected after trial");
    require(!abortTrial(active, slot), "never roll back after promotion");
    // A restart from an alternate slot must preserve the previous slot.
    // The base still owns cold launch dispatch but cannot claim the trial.
    require(prepare(active, package(3), 3), "prepare a second update");
    require(!selectRuntime(base, slot, nullptr, true), "stale writer cannot claim restart");
    require(selectRuntime(active, slot, &selectedBuild, true) && slot == "b" && selectedBuild == 3,
            "restart from active slot");
    const Installation failed{ base.home, 1, 3, "b" };
    require(abortTrial(failed, slot) && slot == "a", "preflight failure restores previous slot");
    require(!abortTrial(failed, slot), "fallback cannot restart a second time");
    require(selectRuntime(base, slot) && slot == "a" && confirm(active),
            "previous reader reopens the same profile");
    child(2, "a");
    child(0, "b");
    require(selectRuntime(base, slot) && slot == "a", "recover to previously confirmed reader");
    child(2, "a");
    require(selectRuntime(base, slot) && slot == "b", "second trial");
    const Installation newer{ base.home, 1, 3, "b" };
    const auto marker = base.home.filePath("profile/.reader-build");
    QFile floor(marker);
    require(floor.rename(marker + ".backup") && base.home.mkdir(marker), "block marker");
    require(!confirm(newer), "marker failure prevents confirmation");
    require(base.home.rmdir(marker) && floor.rename(marker), "recover marker");
    require(confirm(newer), "confirm second trial");
    require(floor.open(QFile::WriteOnly) && floor.write("1 2") == 3,
            "interrupt after journal promotion before marker rename");
    floor.close();
    require(selectRuntime(base, slot) && slot == "b" && confirm(newer), "retry marker");
    require(floor.open(QFile::ReadOnly) && floor.readAll() == "1 3", "marker repaired");
    require(!abortTrial(newer, slot) && !confirm(active), "no recovery after profile access");
    floor.close();
    require(!confirm({ base.home, 2, 2, {} }), "intermediate manual overlay");
    require(confirm({ base.home, 4, 4, {} }), "newer manual overlay");
    require(!confirm(newer), "stale confirmed slot after manual upgrade");
    require(data.open(QFile::ReadOnly) && data.readAll() == "original", "unchanged profile");
    QFile state(base.directory() + "/state");
    require(state.open(QFile::WriteOnly) && state.write("broken") == 6, "damage state");
    state.close();
    require(!selectRuntime(base, slot), "no silent downgrade after state loss");
    require(state.remove() && !confirm(base), "lost state preserves profile minimum");
    return 0;
}
