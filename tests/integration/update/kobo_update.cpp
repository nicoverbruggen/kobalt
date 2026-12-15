// Run the device verifier and downloader against the loopback release fixture.
#include "download.h"
#include "stage.h"
#include "transaction.h"
#include "reader_image.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLibrary>
#include <QTimer>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QFileInfo>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "bootstrap") {
        QLibrary bootstrap("./firmware/imageformats/libkobalt.so");
        if (!bootstrap.load())
            qFatal("%s", qPrintable(bootstrap.errorString()));
        if (args[2] == "failed")
            return 0;
        // The fixture core exits the event loop when the real readiness check runs.
        QTimer::singleShot(10000, &app, [] { qFatal("Bootstrap did not load the reader"); });
        return app.exec();
    }
    if (args.size() == 3 && args[1] == "interrupt-prepare") {
        using namespace kobalt::update;
        const QString root = args[2];
        const auto interrupt = [&](Phase phase, qint64, qint64) {
            if (phase == Phase::Install
                && !QDir().rename(root + "/releases/incoming", root + "/detached"))
                qFatal("Cannot interrupt installation");
        };
        return transact(root, Operation::Prepare, {}, {}, interrupt).state == State::Restart ? 0 : 1;
    }
    if (args.size() == 4 && args[1] == "image") {
        QString error;
        const auto image = kobalt::update::verifiedImage(args[3], args[2].toInt(), error);
        if (!image) {
            fprintf(stderr, "%s\n", qPrintable(error));
            return 1;
        }
        printf("%lld\n",
               static_cast<long long>(QFileInfo(image->path() + "/module/kobalt.so").size()));
        return 0;
    }
    if (args.size() != 4 && args.size() != 5)
        return 2;
    QElapsedTimer elapsed;
    elapsed.start();
    const bool cancel = args.value(4) == "--revoke-storage";
    kobalt::update::Download client(args[2].toInt(),
                                    [&] { return !cancel || elapsed.elapsed() < 250; });
    client.useFixture(args[1].toUShort());
    kobalt::update::Package release;
    QString error;
    using kobalt::UpdateChannel;
    const bool nightly = args.value(4) == "--nightly";
    const bool stable = args.value(4) == "--check-stable";
    const auto installedBuild = qgetenv("KOBALT_TEST_INSTALLED_BUILD").toInt();
    if (!client.check(args[3], release, error,
                      stable            ? UpdateChannel::Stable
                              : nightly ? UpdateChannel::Nightly
                                        : UpdateChannel::Beta,
                      installedBuild)) {
        fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    if (release.tag.isEmpty()) {
        puts("current");
        return 0;
    }
    if (stable) {
        puts(qPrintable(release.tag));
        return 0;
    }
    using kobalt::update::Phase;
    qint64 downloaded = 0, unpacked = 0, unpackTotal = 0;
    bool verified = false;
    const auto progress = [&](Phase phase, qint64 count, qint64 total) {
        if (phase == Phase::Verify) {
            verified = true;
            return;
        }
        auto &previous = phase == Phase::Download ? downloaded : unpacked;
        if (count < previous || count > total || (phase == Phase::Unpack && !verified))
            qFatal("Invalid update progress");
        previous = count;
        if (phase == Phase::Unpack)
            unpackTotal = total;
    };
    QTemporaryFile file;
    if (!file.open() || !client.fetch(file, error, progress)) {
        fprintf(stderr, "%s: %s\n", client.transferFailed() ? "retry download" : "failed", qPrintable(error));
        return 1;
    }
    if (args.size() == 5 && !nightly
        && !kobalt::update::stagePackage(file, args[4], release, installedBuild, error, progress)) {
        fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    if (!verified || downloaded != release.size
        || (args.size() == 5 && !nightly && (!unpackTotal || unpacked != unpackTotal)))
        return 1;
    printf("%s %s\n", qPrintable(release.tag), qPrintable(release.filename));
    return 0;
}
