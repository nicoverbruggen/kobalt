// Run the device verifier and downloader against the loopback release fixture.
#include "download.h"
#include "stage.h"
#include "transaction.h"
#include "hosts/kobo/common/update_return.h"
#include "reader_image.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLibrary>
#include <QTimer>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QFileInfo>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

// Only a matching account, local path and exact edition can reopen the saved book.
static QString returnTicket()
{
    using kobalt::nickel::UpdateReturn;
    const QString path = "/mnt/onboard/Stories #1%20.epub";
    const UpdateReturn book{ "file://" + path, path, "user:", QByteArray(64, 'a') };
    constexpr qint64 now = 1760000000000;
    const auto ticket = book.ticket(now, true);
    bool library = false;
    if (ticket.isEmpty() || ticket.contains("Stories")
        || !book.matches(ticket, now + 50000, library) || !library
        || book.matches(ticket, now - 1, library) || book.matches(ticket, now + 600001, library)
        || book.matches(ticket.left(ticket.size() - 1), now, library)
        || book.matches(ticket + "x", now, library)
        || !book.matches(book.ticket(now, false), now, library) || library)
        qFatal("Incorrect trial book expiry or launch context");
    auto changed = book;
    changed.account += "new";
    if (changed.matches(ticket, now, library))
        qFatal("A different account can reopen the book");
    changed.account.clear();
    if (!changed.ticket(now, false).isEmpty())
        qFatal("An unavailable account was treated as a signed-out device");
    changed = book;
    changed.fingerprint[0] = 'b';
    if (changed.matches(ticket, now, library))
        qFatal("Another edition can reopen the book");
    changed = book;
    changed.path = "/mnt/onboard/Other.epub";
    if (!changed.ticket(now, false).isEmpty())
        qFatal("Inconsistent local path was accepted");
    changed.identity = "file://" + changed.path;
    if (changed.matches(ticket, now, library))
        qFatal("Another book can reopen the book");
    changed.path = "/mnt/onboard/../Other.epub";
    changed.identity = "file://" + changed.path;
    if (!changed.ticket(now, false).isEmpty())
        qFatal("Path outside onboard storage was accepted");
    return ticket;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "request-return") {
        using namespace kobalt::update;
        const auto result = transact(args[2], Operation::VerifyRestart, returnTicket());
        return result.state == State::Done && result.returnTicket.isEmpty() ? 0 : 1;
    }
    if (args.size() == 5 && args[1] == "accept-lock") {
        using namespace kobalt::update;
        const auto path = QFile::encodeName(args[2] + "/releases");
        const int holder = open(path.constData(), O_RDONLY | O_DIRECTORY);
        if (holder < 0 || flock(holder, LOCK_EX | LOCK_NB) != 0)
            qFatal("Could not hold the release lock");
        int checks = 0;
        const auto available = [&] {
            if (++checks == 2 && args[4] != "busy" && flock(holder, LOCK_UN) != 0)
                qFatal("Could not release the lock");
            return args[4] != "detached" || checks <= 2;
        };
        const auto result = transact(args[2], Operation::Accept, args[3], available);
        close(holder);
        const auto expected = args[4] == "released" ? State::Done : State::Failed;
        const auto ticket = expected == State::Done ? returnTicket() : QString();
        return checks >= 2 && result.state == expected && result.returnTicket == ticket ? 0 : 1;
    }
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
    if (args.size() == 4 && args[1] == "install") {
        using namespace kobalt::update;
        const auto fault = args[3];
        bool permit = true;
        const auto progress = [&](Phase phase, qint64 written, qint64) {
            if (phase == Phase::Unpack && written > 0 && fault == "interrupt-unpack")
                std::_Exit(42); // Simulate process loss without running temporary file destructors.
            if (phase == Phase::Storage && fault == "replaced") {
                QDir root(args[2]);
                if (!root.rename("releases", "detached")
                    || !root.mkpath("releases/current/package"))
                    qFatal("Could not replace the releases directory");
            }
            if (phase == Phase::Storage || (fault == "expand" && phase == Phase::Verify))
                qputenv("KOBALT_TEST_FAULT",
                        fault == "expand" && phase == Phase::Verify ? QByteArray("full")
                                                                    : fault.toLatin1());
            if (phase == Phase::Backup && fault == "backup")
                permit = false;
            if (phase == Phase::Install) {
                if (fault == "late-sync")
                    qputenv("KOBALT_TEST_FAULT", "sync");
                if (fault == "usb")
                    permit = false;
            }
        };
        const auto available = [&] { return permit; };
        const auto result = transact(args[2], Operation::Update, {}, available, progress);
        if (result.state == State::Restart) {
            if (fault == "restart-sync")
                qputenv("KOBALT_TEST_FAULT", "sync");
            if (fault == "restart-usb")
                permit = false;
            const auto checked = transact(args[2], Operation::VerifyRestart, {}, available);
            puts(checked.state == State::Done ? "restart" : "withheld");
        } else if (result.state == State::RecoveryRequired) {
            puts("recovery");
        } else if (result.state == State::StorageFailed) {
            puts("storage");
        } else if (result.state == State::NoSpace) {
            puts("space");
        } else {
            qFatal("Unexpected install result: %s", qPrintable(result.detail));
        }
        return 0;
    }
    if (args.size() == 3 && args[1] == "interrupt-prepare") {
        using namespace kobalt::update;
        const QString root = args[2];
        const auto interrupt = [&](Phase phase, qint64, qint64) {
            if (phase == Phase::Install
                && !QDir().rename(root + "/releases/incoming", root + "/detached"))
                qFatal("Cannot interrupt installation");
        };
        return transact(root, Operation::Prepare, {}, {}, interrupt).state
                        == State::RecoveryRequired
                ? 0
                : 1;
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
    const bool trial = args.value(4) == "--trial";
    client.useFixture(args[1].toUShort(), trial);
    kobalt::update::Package release;
    QString error;
    using kobalt::UpdateChannel;
    const bool nightly = args.value(4) == "--nightly";
    const bool stable = args.value(4) == "--check-stable";
    const auto installedBuild = qgetenv("KOBALT_TEST_INSTALLED_BUILD").toInt();
    if (!client.check(args[3], release, error,
                      trial             ? UpdateChannel::Trial
                              : stable  ? UpdateChannel::Stable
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
        fprintf(stderr, "%s: %s\n", client.transferFailed() ? "retry download" : "failed",
                qPrintable(error));
        return 1;
    }
    if (args.size() == 5 && !nightly && !trial
        && !kobalt::update::stagePackage(file, args[4], release, installedBuild, error, progress)) {
        fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    if (!verified || downloaded != release.size
        || (args.size() == 5 && !nightly && !trial && (!unpackTotal || unpacked != unpackTotal)))
        return 1;
    printf("%s %s\n", qPrintable(release.tag), qPrintable(release.filename));
    return 0;
}
