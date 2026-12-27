// Validation waits for a running import and for interface fonts, even after USB interrupts them.
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/reader_environment.h"
#include "engine/engine_worker.h"
#include "tests/support/check.h"
#include "tests/support/font_fixtures.h"
#include "ui/style/fonts.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTimer>
#include <atomic>

// The reader's display code links this. The test starts no reader, so nothing calls it.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    return nullptr;
}

using namespace kobalt;
using kobalt::nickel::Validation;

class FSSyncManager
{
public:
    bool syncing = false;
    bool isSyncing() const;
};

bool FSSyncManager::isSyncing() const
{
    return syncing;
}

class N3FSSyncManager : public FSSyncManager
{
public:
    static N3FSSyncManager *sharedInstance();
};

N3FSSyncManager *N3FSSyncManager::sharedInstance()
{
    static N3FSSyncManager manager;
    return &manager;
}

namespace {
// A late coordinator gets only the time left since startup.
void checkImportWait()
{
    auto *manager = N3FSSyncManager::sharedInstance();
    require(!NativeLifecycle::shouldWaitForImport(0), "Kobalt waits without an import");
    require(NativeLifecycle::importIdle(), "An idle library blocked the update return");
    manager->syncing = true;
    require(NativeLifecycle::shouldWaitForImport(299999), "A running import was missed");
    require(!NativeLifecycle::shouldWaitForImport(300000), "Import wait exceeded five minutes");
    require(!NativeLifecycle::importIdle(), "Update returned to a book during import");
    manager->syncing = false;
}

// Lets the worker finish without delivering its results to this thread.
void finishWorker()
{
    QSemaphore done;
    qt::invoke(engineWorker(), [&] { done.release(); }, Qt::QueuedConnection);
    done.acquire();
}

template <typename Condition>
bool waitFor(Condition condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 30000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return condition();
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkImportWait();
    require(argc == 2, "Pass the prepared assets");
    QTemporaryDir root;
    require(root.isValid()
                    && !test::copyOpeningFontFixture(QString::fromLocal8Bit(argv[1]), root.path())
                                .isEmpty(),
            "The asset fixture is missing");
    nickel::ReaderEnvironment environment(root.path());
    environment.paths.directory = root.path();
    std::atomic<quint64> storage{ 1 };
    int finished = 0;
    const auto verify = [&](const char *reason) {
        environment.verifyAssets(
                &app, reason, [&](bool) { ++finished; }, [&] { return storage.load(); });
    };
    // What the coordinator's timer relies on, at any moment.
    const auto waits = [&] {
        return !environment.canValidateInstallation()
                && environment.validation != Validation::Failed;
    };

    verify("boot");
    require(waits(), "Validation can start before the asset check");
    finishWorker();
    // The worker is done, but its fonts are not here yet.
    require(environment.assetsAvailable() && !ui::initializeInterfaceFonts(environment.assets),
            "The test does not reach the moment between the asset check and the fonts");
    environment.validation = Validation::Pending;
    require(waits(), "Validation can start while the interface fonts are on their way");

    // Nickel takes storage for USB in that same moment.
    storage = 0;
    require(waitFor([&] { return finished == 1; }), "The interrupted check did not end");
    require(!environment.assetsAvailable() && waits(),
            "USB during the font read lets validation start or fail");

    // The next mount checks everything again, with validation already pending.
    storage = 2;
    verify("usb");
    finishWorker();
    require(environment.assetsAvailable() && waits(),
            "Validation can start before the fonts of the new mount are here");
    require(waitFor([&] { return finished == 2; }), "The check after USB did not end");
    require(environment.canValidateInstallation()
                    && ui::initializeInterfaceFonts(environment.assets),
            "Validation cannot start with the fonts in place");
    // The engine worker joins on aboutToQuit.
    QTimer::singleShot(0, &app, SLOT(quit()));
    return app.exec();
}
