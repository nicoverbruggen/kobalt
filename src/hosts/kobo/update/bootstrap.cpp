#include "core_loading.h"
#include "reader_image.h"
#include "transaction.h"
#include <QProcess>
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
#ifdef KOBALT_BOOTSTRAP_FIXTURE
#  define KOBALT_FIRMWARE "./firmware"
#  define KOBALT_REBOOT "./no-reboot"
#  define KOBALT_READY_INTERVAL 5
#else
#  define KOBALT_FIRMWARE "/usr/local/Kobo"
#  define KOBALT_REBOOT "/sbin/reboot"
#  define KOBALT_READY_INTERVAL 1000
#endif
constexpr char plugin[] = KOBALT_FIRMWARE "/imageformats/libkobalt.so";
constexpr char failsafe[] = KOBALT_FIRMWARE "/libkobalt.so.failsafe";

// A rename changes both directories. Flush their entries without forcing
// Nickel to flush every mounted filesystem during startup.
void syncPluginDirectories()
{
    for (const char *path : { KOBALT_FIRMWARE "/imageformats", KOBALT_FIRMWARE }) {
        const int fd = ::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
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
        const auto boot = transact(root, uninstall ? Operation::Uninstall : Operation::Start);
        const bool trial = boot.state == State::Trial;
        // During a trial the durable attempt marker guards the next boot:
        // a crash restores the previous package before its code is loaded.
        if (!trial && ::rename(plugin, failsafe) != 0)
            return;
        if (!trial)
            syncPluginDirectories();
        // No reader code ran. Leave the plugin parked for an explicit retry
        // in Manage Mods after the storage problem is fixed.
        if (boot.state == State::Failed)
            return;
        qputenv("KOBALT_TRIAL_TOKEN", trial ? boot.detail.toLatin1() : QByteArray());
        QString error;
        const auto load = [&] {
            copy = verifiedImage(root + "/releases/current", QT_VERSION >> 16, error);
            if (!copy)
                return false;
            core.setFileName(copy->path() + "/module/kobalt.so");
            core.setLoadHints(coreLoadHints());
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
            if (::rename(plugin, failsafe) != 0)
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
                QObject::connect(&check, &QTimer::timeout, [this, ready, watchingTrial, uninstall] {
                    if (ready() && QFile::exists(core.fileName())) {
                        if (!watchingTrial && ::rename(failsafe, plugin) == 0)
                            syncPluginDirectories();
                        check.stop();
                    } else if (++checks >= 120) {
                        check.stop();
                        if (watchingTrial)
                            QProcess::startDetached(QStringLiteral(KOBALT_REBOOT), QStringList());
                        else if (uninstall)
                            removeFailsafe();
                        // Otherwise the reader refused to start. Leave the
                        // plugin parked, so Manage Mods can retry it.
                    }
                });
                check.start(KOBALT_READY_INTERVAL);
                return;
            }
            error = core.errorString();
        }
        std::fprintf(stderr, "Kobalt core startup failed: %s\n", qPrintable(error));
        if (watchingTrial)
            QProcess::startDetached(QStringLiteral(KOBALT_REBOOT), QStringList());
        // Keep Retry available for a package that cannot be copied or loaded.
        else if (uninstall)
            removeFailsafe();
    }

    void removeFailsafe()
    {
        check.stop();
        // If the core could not load, NickelHook could not clear the receipt.
        // Leaving it without an uninstall marker would remove the next install.
        QFile::remove(QStringLiteral(KOBALT_CONFIG_DIR "/.initialized"));
        if (::unlink(failsafe) == 0)
            syncPluginDirectories();
    }
};

// Keep the loaded core and its private files alive for all Nickel callbacks.
Startup *const startup = new Startup;
} // namespace
