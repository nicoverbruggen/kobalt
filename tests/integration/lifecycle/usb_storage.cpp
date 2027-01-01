#include "suite.h"
#include "fixture.h"
#include <QSemaphore>
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <unistd.h>

using namespace lifecycle;

namespace {
struct References
{
    int total = 0;
    QStringList files, mappings;
};

// Read the kernel's targets directly. Resolving a symlink through QFileInfo
// can lose the name of a file unlinked while a worker still has it open.
References references(const char *stage)
{
    References result;
    const auto root = QFile::encodeName(QFileInfo(profile).canonicalFilePath() + '/');
    const auto assets =
            QFile::encodeName(QFileInfo(test::readerAssets().root()).canonicalFilePath() + '/');
    if (root == "/" || assets == "/")
        qFatal("Cannot resolve test storage");
    auto *dir = ::opendir("/proc/self/fd");
    if (!dir)
        qFatal("Cannot enumerate descriptors");
    while (auto *entry = ::readdir(dir)) {
        if (entry->d_name[0] == '.' || std::atoi(entry->d_name) == dirfd(dir))
            continue;
        char target[4096];
        const auto n = ::readlinkat(dirfd(dir), entry->d_name, target, sizeof(target));
        if (n < 0 && errno == ENOENT)
            continue;
        if (n < 0 || size_t(n) == sizeof(target))
            qFatal("Cannot read descriptor target");
        ++result.total;
        const QByteArray path(target, n);
        if (path.startsWith(root) || path.startsWith(assets) || path + "/" == root
            || path + "/" == assets)
            result.files.append(QFile::decodeName(path));
    }
    ::closedir(dir);
    QFile maps("/proc/self/maps");
    if (!maps.open(QIODevice::ReadOnly))
        qFatal("Cannot inspect mappings");
    for (const auto &line : maps.readAll().split('\n')) {
        if (line.contains(root) || line.contains(assets))
            result.mappings.append(QString::fromUtf8(line));
    }
    qInfo() << stage << result.total << result.files << result.mappings;
    return result;
}
} // namespace

void ReaderLifecycleTests::usbStorageLifetime()
{
    const auto paths = testPaths();
    const QString first = profile + "/first.epub", second = profile + "/second.epub";
    QVERIFY(QFile::copy(textBook, first));
    QVERIFY(QFile::copy(coverBook(), second));
    const auto restore = qScopeGuard([] {
        storage::reopenProfile();
        storage::blockSleepSnapshotWork(false);
    });
    int baseline = -1;
    const auto finishUsb = [&] {
        auto done = std::make_shared<std::atomic_bool>(false);
        storage::afterSleepSnapshotWork([done] { done->store(true); });
        QTRY_VERIFY(done->load());
        storage::closeProfile(true);
        const auto released = references("usb");
        QVERIFY(released.files.isEmpty());
        QVERIFY(released.mappings.isEmpty());
        // Allow one-time initialization on the first open. Compare subsequent drains.
        if (baseline < 0)
            baseline = released.total;
        QVERIFY(released.total <= baseline);
        storage::reopenProfile();
        storage::blockSleepSnapshotWork(false);
    };
    references("start");
    // Make sure the mapping check sees an unlinked file after its descriptor closes.
    QFile probe(profile + "/probe");
    QVERIFY(probe.open(QIODevice::ReadWrite));
    QVERIFY(probe.resize(4096));
    auto *mapping = probe.map(0, 4096);
    QVERIFY(mapping);
    QVERIFY(QFile::remove(probe.fileName()));
    probe.close();
    QVERIFY(!references("mapped").mappings.filter("probe (deleted)").isEmpty());
    QVERIFY(probe.unmap(mapping));
    for (int i = 0; i < 4; ++i) {
        const auto path = i % 2 ? second : first;
        ReaderFixture host(paths, testFonts, testPlaceholder);
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(path);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QVERIFY(references("reading").files.contains(path));
        if (i == 2) {
            const auto copy = path + ".copy";
            QVERIFY(QFile::copy(path, copy));
            QCOMPARE(::rename(QFile::encodeName(copy), QFile::encodeName(path)), 0);
            QVERIFY(references("replaced").files.contains(path + " (deleted)"));
        }
        if (i == 3) {
            QVERIFY(QFile::remove(path));
            QVERIFY(references("deleted").files.contains(path + " (deleted)"));
        }
        const bool reading = i >= 2;
        if (reading)
            storage::blockSleepSnapshotWork(true);
        host.shutdown(reading);
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        if (!reading) {
            storage::closeProfileAfterBook();
            QVERIFY(references("closed").files.contains(paths.database()));
            storage::blockSleepSnapshotWork(true);
        }
        finishUsb();
        if (QTest::currentTestFailed())
            return;
    }

    for (bool cancel : { false, true }) {
        const auto identity = QUrl::fromLocalFile(first).toString();
        const auto saved = storage::readBookState(paths, identity).object;
        const auto preferences = appearance::readerPreferences(
                storage::readPreferences(paths.preferences()).object, saved);
        auto source = native::openLocalPublication(first);
        QVERIFY(source);
        auto lease = std::make_shared<SourceLease>();
        auto preload = std::make_unique<ReaderSession>(testFonts, testPlaceholder);
        OpenRequest request{ identity,
                             first,
                             readerInterface().readingViewport(nativeSize, preferences),
                             saved,
                             {},
                             lease,
                             source->resources(lease) };
        preload->setScreenSize(nativeSize);
        request.appearanceDefaults = appearance::bookDefaults(preferences, preload->marginLimit());
        auto entered = std::make_shared<QSemaphore>();
        auto resume = std::make_shared<QSemaphore>();
        if (cancel) {
            request.resources = [entered, resume, factory = std::move(request.resources)](
                                        const auto &sizes, const auto &root, auto stop) {
                entered->release();
                if (!resume->tryAcquire(1, 10000))
                    qFatal("Opening did not resume");
                return factory(sizes, root, stop);
            };
        }
        std::unique_ptr<ReaderSession> kept;
        bool completed = false;
        preload->open(std::move(request), [&](OpeningResult result) {
            if (result.ready() && preload)
                kept = preload->retained();
            completed = true;
        });
        if (cancel) {
            QTRY_VERIFY_WITH_TIMEOUT(entered->available(), 5000);
            QVERIFY(references("preloading").files.contains(first));
            storage::blockSleepSnapshotWork(true);
            lease->cancel();
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(completed, 30000);
            QVERIFY(kept);
        }
        preload.reset();
        source.reset();
        resume->release();
        auto drained = std::make_shared<std::atomic_bool>(false);
        ReaderSession::drain(
                [drained] { releaseResourceConnections([drained] { drained->store(true); }); });
        QTRY_VERIFY_WITH_TIMEOUT(drained->load(), 10000);
        if (!cancel) {
            QVERIFY(references("retained").files.contains(first));
            ReaderFixture host(paths, testFonts, testPlaceholder);
            QSignalSpy opened(&host, &ReaderFixture::opened);
            QSignalSpy reused(&host, &ReaderFixture::reused);
            host.open(first, nativeSize, std::move(kept));
            QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
            QCOMPARE(reused.count(), 1);
            QCOMPARE(references("reused").files.count(first), 1);
            storage::blockSleepSnapshotWork(true);
            host.shutdown(true);
            QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        }
        finishUsb();
        if (QTest::currentTestFailed())
            return;
    }
    ReaderFixture failed(paths, testFonts, testPlaceholder);
    QSignalSpy errors(&failed, &ReaderFixture::failed);
    failed.open(second);
    QTRY_COMPARE(errors.count(), 1);
    failed.resources = [](auto) {
        return ResourceFactory(
                [](const auto &, const auto &, auto) { return std::shared_ptr<ResourceCache>{}; });
    };
    failed.open(first);
    QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 2, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(failed.idle(), 10000);
    storage::blockSleepSnapshotWork(true);
    finishUsb();
}
