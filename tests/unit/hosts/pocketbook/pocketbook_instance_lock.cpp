#include "hosts/pocketbook/instance_lock.h"
#include <QCoreApplication>
#include <QProcess>
#include <QTest>
#include <QTimer>
#include <memory>
#include <fcntl.h>
#include <unistd.h>

using namespace kobalt::pocketbook;

static void check(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}

// Use a second process to exercise the actual launcher handshake and peer checks.
int main(int argc, char **argv)
{
    if (argc == 4) {
        QCoreApplication app(argc, argv);
        const auto key = app.arguments()[1];
        InstanceLock instance("v2", key);
        if (app.arguments()[2] == "replace") {
            check(instance.claimProfile({}) == ProfileClaim::Owner, "Replacement owner");
            check(instance.passToRestart(), "Keep listener through exec");
            InstanceLock other("v2", key + "-other");
            check(!other.ownsRestartSocket(), "Reject different listener");
            const auto pid = QByteArray::number(getpid());
            execl(argv[0], argv[0], argv[1], "replaced", pid.constData(), nullptr);
            return 3;
        }
        check(app.arguments()[3].toInt() == getpid(), "Same task after exec");
        const auto fd = qgetenv("KOBALT_PB_RESTART").split(':').last().toInt();
        check(instance.ownsRestartSocket() && instance.adoptRestartSocket(), "Recover listener");
        check((fcntl(fd, F_GETFD) & FD_CLOEXEC) && !qEnvironmentVariableIsSet("KOBALT_PB_RESTART"),
              "Do not leak listener to helpers");
        instance.handleRequests(
                app, [](const QString &) { return false; }, [] {},
                [&] {
                    QTimer::singleShot(10, &app, &QCoreApplication::quit);
                    return true;
                });
        puts("ready");
        fflush(stdout);
        QTimer::singleShot(5000, &app, [] { QCoreApplication::exit(4); });
        return app.exec();
    }
    if (argc == 3) {
        InstanceLock instance("v2", QString::fromLocal8Bit(argv[1]));
        const auto book = QString::fromLocal8Bit(argv[2]);
        const auto result = instance.forward(book);
        if (result != ProfileClaim::Available)
            return int(result);
        QCoreApplication app(argc, argv);
        return int(instance.claimProfile(book));
    }
    QCoreApplication app(argc, argv);

    const auto name = QStringLiteral("kobalt-launch-test-%1").arg(app.applicationPid());
    const auto launch = [&](const QString &book = {}) {
        QProcess child;
        child.start(app.applicationFilePath(), { name, book });
        check(QTest::qWaitFor([&] { return child.state() == QProcess::NotRunning; }, 12000)
                      && child.exitStatus() == QProcess::NormalExit
                      && child.error() == QProcess::UnknownError,
              "The launcher must complete the request");
        return ProfileClaim(child.exitCode());
    };

    QProcess replacement;
    replacement.start(app.applicationFilePath(), { name, "replace", "" });
    check(replacement.waitForReadyRead() && replacement.readLine() == "ready\n",
          "New runtime inherited the profile listener");
    check(launch() == ProfileClaim::Forwarded && replacement.waitForFinished()
                  && replacement.exitCode() == 0,
          "Route a second launcher to the updated reader");

    auto reader = std::make_unique<InstanceLock>("v2", name);
    check(reader->forward({}) == ProfileClaim::Available, "A cold launch still needs a listener");
    check(reader->claimProfile({}) == ProfileClaim::Owner, "Claim an unused profile");
    bool parked = true;
    int activations = 0, closed = 0;
    const QString path = QStringLiteral("/mnt/ext1/Books/Émile 1.epub");
    QString requested;
    const auto close = [&] {
        ++closed;
        QTimer::singleShot(0, &app, [&] { reader.reset(); });
    };
    const auto activate = [&] {
        ++activations;
        return parked;
    };
    const auto open = [&](const QString &book) {
        requested = book;
        return book == path;
    };
    reader->handleRequests(app, open, close, activate);

    check(launch() == ProfileClaim::Forwarded && activations == 1 && !closed && requested.isEmpty(),
          "The Applications tile resumes the parked reader");
    check(launch(path) == ProfileClaim::Forwarded && requested == path && activations == 1
                  && !closed,
          "A book launch still reaches the existing process with the original path");
    check(launch("/missing.epub") == ProfileClaim::Failed && requested == "/missing.epub"
                  && activations == 1 && !closed,
          "A rejected book must never replace the owner");
    parked = false;
    check(launch() == ProfileClaim::Owner && activations == 2 && closed == 1 && !reader,
          "An owner declining activation must release its profile before replacement");

    for (const auto &book : { QString(), path }) {
        reader = std::make_unique<InstanceLock>("v2", name);
        check(reader->claimProfile({}) == ProfileClaim::Owner, "Owner is saving before exit");
        bool draining = false;
        reader->handleRequests(app, open, close, activate, [&] {
            if (!draining) {
                draining = true;
                QTimer::singleShot(100, &app, [&] { reader.reset(); });
            }
            return true;
        });
        check(launch(book) == ProfileClaim::Owner && draining && !reader && closed == 1,
              "Wait for pending writes before claiming either launcher");
    }

    parked = true;
    reader = std::make_unique<InstanceLock>("v1", name);
    check(reader->claimProfile({}) == ProfileClaim::Owner, "Run an older reader");
    reader->handleRequests(app, open, close, activate);
    check(launch() == ProfileClaim::Owner && activations == 2 && closed == 2 && !reader,
          "After an upgrade Applications must wait for the old reader to close");
}
