#include "hosts/shared/updates/ota.h"
#include "ui/controls/progress_bar.h"
#include "ui/style/metrics.h"
#include "../../unit/publication/zip_fixture.h"
#include "build_info.h"
#include <QApplication>
#include <QPushButton>
#include <QTimer>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>

using namespace kobalt;
using namespace kobalt::readerota;

namespace {
class Online final : public SyncNetwork
{
public:
    bool connected() const override { return true; }

    void cancel() override { }

    void prepare(bool, std::function<void(bool)> done) override { done(true); }
};

QByteArray feed;
QByteArray package;
int requests = 0;

// The writer runs in a separate process, just like the reader that quits
// after staging. Leave the host display adapter unmodified.
int acceptOffer(QApplication &app, const Installation &base, bool automaticRestart)
{
    QWidget host;
    host.resize(900, 1200);
    host.show();
    int restarts = 0;
    Restart restart;
    if (automaticRestart)
        restart = [&](int build, std::function<void()>) {
            require(build == base.installed + 1, "restart the offered build");
            ++restarts;
            host.close();
        };
    const auto check = updater(
            &host, base, QUrl("https://example.invalid/release.json"),
            [] { return std::make_unique<Online>(); }, [&host] { return host.palette(); }, restart);
    const auto manual = [&](UpdateOffer done) {
        check(UpdateChannel::Stable, UpdateCheckMode::Manual, std::move(done));
    };
    manual([](QString, std::function<void()> install) {
        require(bool(install), "manual update offered");
        install();
        require(transferActive(), "hold the device awake during download");
    });
    QTimer poll;
    bool deferred = false;
    QObject::connect(&poll, &QTimer::timeout, &host, [&] {
        const auto button = deferred ? "exitAfterUpdate" : "updateLater";
        for (auto *action : host.findChildren<QPushButton *>(button)) {
            if (!action->isVisible())
                continue;
            action->click();
            if (!deferred) {
                deferred = true;
                require(host.isVisible(), "deferred exit");
                manual([](QString status, std::function<void()> install) {
                    require(status.isEmpty() && !install, "reoffer exit without a new download");
                });
            }
            return;
        }
    });
    if (!automaticRestart)
        poll.start(10);
    QTimer::singleShot(5000, &host, [] { QCoreApplication::exit(2); });
    return app.exec() == 0 && !transferActive() && !host.isVisible() && deferred != automaticRestart
                    && restarts == int(automaticRestart) && requests == 1
            ? 0
            : 1;
}
} // namespace

// Replace only transport. Exercise the real asynchronous UI and ZIP staging.
QByteArray kobalt::readerota::fetchFeed(const QUrl &)
{
    return feed;
}

bool kobalt::readerota::downloadRelease(const Installation &base, const QUrl &,
                                        const Release &release, const Progress &progress)
{
    ++requests;
    progress(UpdateStep::Download, 1, 2);
    // Observe the actual modal between the queued download and verify updates.
    QMetaObject::invokeMethod(
            qApp,
            [] {
                require(transferActive(), "hold through queued progress");
                for (auto *window : QApplication::topLevelWidgets()) {
                    auto *bar = dynamic_cast<ui::ProgressBar *>(
                            window->findChild<QWidget *>("readerUpdateProgress"));
                    if (bar && bar->isVisible() && bar->value() == 50) {
                        const int gap =
                                bar->parentWidget()->height() - bar->geometry().bottom() - 1;
                        require(gap >= ui::metrics::notice::cardMargins.bottom(),
                                "leave space below the update bar");
                        return;
                    }
                }
                require(false, "show download progress before staging");
            },
            Qt::QueuedConnection);
    QTemporaryFile archive(base.home.filePath("download-XXXXXX"));
    return archive.open() && archive.write(package) == package.size()
            && stage(base, archive, release, progress);
}

// Exercise the same selector the stock launcher runs before preflight.
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    const auto number = QString::fromLatin1(kobaltBuildNumber).toInt();
    const bool automaticRestart = argc == 3 && app.arguments().at(1) == "--restart";
    const bool writer = automaticRestart || (argc == 3 && app.arguments().at(1) == "--stage");
    require(tmp.isValid() && number > 0 && (writer || argc == 2), "Kindle test installation");
    const Installation base{
        QDir(writer ? app.arguments().at(2) : tmp.path()), number, number, {}, Target::Kindle
    };
    const Installation next{ base.home, number, number + 1, "a", Target::Kindle };
    QFile data(base.home.filePath("data/book"));
    if (!writer) {
        require(confirm(base), "first run");
        require(data.open(QFile::WriteOnly) && data.write("position") == 8, "book position");
        data.close();
    }

    QMap<QString, QByteArray> files;
    const QString version = "v1.1";
    const QJsonObject ota{ { "format", "kindle-v1" }, { "buildNumber", next.installed } };
    files["kobalt/assets/manifest.json"] =
            QJsonDocument(QJsonObject{ { "readerOta", "kindle-v1" },
                                       { "buildNumber", next.installed },
                                       { "version", version } })
                    .toJson();
    files["kobalt/launcher/launch.sh"] = "USB only";
    files["documents/Kobalt.sh"] = "USB only";
    for (const auto &abi : { "kindle-armhf", "kindle-softfp" })
        for (const auto &name :
             { "bin/kobalt", "bin/qt.conf", "bin/kobalt-device-info", "bin/kobalt-power-bridge",
               "bin/kobalt-repaint", "lib/libQt6Core.so.6", "plugins/platforms/libqkindle.so",
               "plugins/sqldrivers/libqsqlite.so", "plugins/tls/libqopensslbackend.so" })
            files[QStringLiteral("kobalt/runtime/") + abi + "/" + name] = "payload";
    const auto stageFiles = [&] {
        const auto bytes = test::zipFixture::zip(files, {}, true);
        QTemporaryFile archive(base.home.filePath("archive-XXXXXX"));
        require(archive.open() && archive.write(bytes) == bytes.size(), "write archive");
        const auto hash = QString::fromLatin1(
                QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const QJsonObject entry{ { "sha256", hash },
                                 { "size", bytes.size() },
                                 { "file", "kobalt-kindle-universal-" + hash + ".zip" },
                                 { "version", version },
                                 { "ota", ota } };
        const auto json =
                QJsonDocument(QJsonObject{ { "packages", QJsonObject{} }, { "kindle", entry } })
                        .toJson();
        Release release;
        require(selectRelease(json, UpdateChannel::Stable, number, release) && !release.build,
                "PocketBook ignores Kindle");
        require(selectRelease(json, UpdateChannel::Stable, number, release, Target::Kindle)
                        && release.build == next.installed,
                "Kindle release");
        if (writer) {
            package = bytes;
            feed = json;
            return true;
        }
        return stage(base, archive, release);
    };
    if (writer)
        return stageFiles() ? acceptOffer(app, base, automaticRestart) : 1;
    const auto stageAndQuit = [&](const QString &mode) {
        return QProcess::execute(app.applicationFilePath(), { mode, tmp.path() }) == 0;
    };
    const auto select = [&] {
        QProcess child;
        child.start(app.arguments().at(1), { "--select-kindle-runtime", tmp.path() });
        require(child.waitForFinished() && child.exitStatus() == QProcess::NormalExit
                        && !child.exitCode(),
                "launcher selection");
        return child.readAllStandardOutput().trimmed();
    };
    const QString bridge = "kobalt/runtime/kindle-softfp/bin/kobalt-power-bridge";
    files.remove(bridge);
    require(!stageFiles() && select().isEmpty(), "missing power helper");
    files[bridge] = "payload";
    files["kobalt/data/book"] = "overwrite";
    require(!stageFiles() && select().isEmpty(), "profile write rejected");
    files.remove("kobalt/data/book");
    const QString manifest = "kobalt/assets/manifest.json";
    const auto original = files.value(manifest);
    auto trial = QJsonDocument::fromJson(original).object();
    trial.insert("readerTrial", true);
    files[manifest] = QJsonDocument(trial).toJson();
    require(!stageFiles() && select().isEmpty(), "regular reader refuses local trial");
    files[manifest] = original;
    const auto selected = QByteArray::number(number) + "/a";
    require(stageAndQuit("--stage") && select() == "trial:" + selected, "trial");
    bool updated = true;
    require(select().isEmpty() && confirm(base, &updated) && !updated,
            "failed preflight rolls back without announcing success");
    require(stageAndQuit("--restart") && select() == "trial:" + selected && confirm(next, &updated)
                    && updated,
            "announce the confirmed update");
    require(confirm(next, &updated) && !updated, "ordinary reopen does not repeat the notice");
    // Reproduce a stop between the state and marker commits. The old
    // profile still needs the selected reader and deferred indexing.
    QFile marker(base.profile() + "/.reader-build");
    const auto old = QByteArray::number(number) + " " + QByteArray::number(number);
    require(marker.open(QFile::WriteOnly) && marker.write(old) == old.size(), "old marker");
    marker.close();
    require(select() == "trial:" + selected && confirm(next, &updated) && !updated,
            "finishing the marker does not repeat the notice");
    require(select() == selected && !confirm(base), "keep upgraded profile");
    require(!QFileInfo::exists(next.runtime() + "/launcher") && !base.home.exists("documents"),
            "keep launchers");
    require(QFileInfo(next.runtime() + "/runtime/kindle-softfp/bin/kobalt-power-bridge")
                    .isExecutable(),
            "helper permissions");
    require(data.open(QFile::ReadOnly) && data.readAll() == "position", "position preserved");
    require(marker.open(QFile::WriteOnly) && marker.write("broken") == 6, "damage marker");
    marker.close();
    QProcess rejected;
    rejected.start(app.arguments().at(1), { "--select-kindle-runtime", tmp.path() });
    require(rejected.waitForFinished() && rejected.exitCode() == 2
                    && rejected.readAllStandardOutput().isEmpty()
                    && rejected.readAllStandardError().contains(".reader-build"),
            "report invalid marker without returning a runtime");
}
