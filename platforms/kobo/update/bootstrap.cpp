#include "reader_image.h"
#include "transaction.h"
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace {
// Both files are on the firmware partition. While the core starts, the system
// plugin is outside Qt's plugin directory, so a crash cannot repeat at boot.
constexpr char plugin[] = "/usr/local/Kobo/imageformats/libkobalt.so";
constexpr char pending[] = "/usr/local/Kobo/libkobalt-bootstrap.pending";

// A rename changes both directories. Flush their entries without forcing
// Nickel to flush every mounted filesystem during startup.
void syncPluginDirectories()
{
    for (const char *path : { "/usr/local/Kobo/imageformats", "/usr/local/Kobo" }) {
        const int fd = ::open(path, O_RDONLY | O_DIRECTORY);
        if (fd >= 0) {
            ::fsync(fd);
            ::close(fd);
        }
    }
}

struct Startup
{
    std::unique_ptr<QTemporaryDir> copy;
    QLibrary core;
    QTimer check;
    int checks = 0;

    Startup()
    {
        using namespace kobalt::update;
        const QString root = QStringLiteral(KOBALT_CONFIG_DIR);
        const bool uninstall = QFile::exists(root + "/.initialized")
                && !QFile::exists(root + "/releases/uninstall")
                && !QFile::exists(root + "/uninstall");
        const auto boot =
                uninstall ? Result{ State::Current, {} } : transact(root, Operation::Start);
        const bool trial = boot.state == State::Trial;
        // During a trial the durable attempt marker guards the next boot:
        // a crash restores the previous package before its code is loaded.
        if (!trial && ::rename(plugin, pending) != 0)
            return;
        if (!trial)
            syncPluginDirectories();
        if (boot.state == State::Failed) {
            removePending();
            return;
        }
        qputenv("KOBALT_TRIAL_TOKEN", trial ? boot.detail.toLatin1() : QByteArray());
        QString error;
        const auto load = [&] {
            copy = verifiedImage(root + "/releases/current", QT_VERSION >> 16, error);
            if (!copy)
                return false;
            core.setFileName(copy->path() + "/module/kobalt.so");
            core.setLoadHints(QLibrary::ResolveAllSymbolsHint
                              | QLibrary::ExportExternalSymbolsHint);
            if (!core.load()) {
                error = core.errorString();
                return false;
            }
            return true;
        };
        bool watchingTrial = trial;
        bool loaded = load();
        if (!loaded && trial && transact(root, Operation::Recover).state == State::Done) {
            // No candidate code was loaded. Start the restored release on this boot.
            qunsetenv("KOBALT_TRIAL_TOKEN");
            if (::rename(plugin, pending) != 0)
                return;
            syncPluginDirectories();
            watchingTrial = false;
            loaded = load();
        }
        if (loaded) {
            // NickelHook parks its own file during startup. It restores
            // the verified private copy once its safeguard has cleared.
            using Ready = bool (*)();
            const auto ready = reinterpret_cast<Ready>(core.resolve("kobaltCoreReady"));
            if (ready) {
                QObject::connect(&check, &QTimer::timeout, [this, ready, watchingTrial] {
                    if (ready() && QFile::exists(core.fileName())) {
                        if (!watchingTrial && ::rename(pending, plugin) == 0)
                            syncPluginDirectories();
                        check.stop();
                    } else if (++checks >= 120) {
                        check.stop();
                        if (watchingTrial)
                            QProcess::startDetached(QStringLiteral("/sbin/reboot"), QStringList());
                        else
                            removePending();
                    }
                });
                check.start(1000);
                return;
            }
            error = core.errorString();
        }
        std::fprintf(stderr, "Kobalt core startup failed: %s\n", qPrintable(error));
        if (watchingTrial)
            QProcess::startDetached(QStringLiteral("/sbin/reboot"), QStringList());
        else
            removePending();
    }

    void removePending()
    {
        check.stop();
        if (::unlink(pending) == 0)
            syncPluginDirectories();
    }
};

// Keep the loaded core and its private files alive for all Nickel callbacks.
Startup *const startup = new Startup;
} // namespace
