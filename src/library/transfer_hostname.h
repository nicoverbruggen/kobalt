#pragma once
#include "transfer_endpoint.h"
#include "support/main_thread.h"
#include <QFileInfo>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <functional>

namespace kobalt::library::transfer {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(QT_NO_PROCESS)
// Use only a firmware-provided responder. The publisher owns the record
// until it exits. No change to the reader's system name or daemon settings.
class Hostname
{
public:
    void start(const QString &address, std::function<void(bool)> changed)
    {
        QString program;
        for (const auto *path : { "/usr/bin/avahi-publish-address", "/usr/bin/avahi-publish",
                                  "/bin/avahi-publish-address", "/bin/avahi-publish" }) {
            const QFileInfo file(QString::fromLatin1(path));
            if (file.isFile() && file.isExecutable()) {
                program = file.filePath();
                break;
            }
        }
        if (program.isEmpty())
            return;
        QProcessEnvironment environment;
        environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
        process.setProcessEnvironment(environment);
        process.setProcessChannelMode(QProcess::MergedChannels);
        QObject::connect(&process, &QProcess::stateChanged, &process,
                         [changed](QProcess::ProcessState state) {
                             if (state == QProcess::NotRunning)
                                 changed(false);
                         });
        QObject::connect(&process, &QProcess::readyRead, &process, [this, changed] {
            while (process.canReadLine() && !withdrawn) {
                const auto result = publication(process.readLine().trimmed());
                if (result == Publication::Published) {
                    timeout.stop();
                    changed(true);
                } else if (result == Publication::Withdrawn) {
                    // Never accept a replacement name chosen on collision.
                    changed(false);
                    withdraw();
                }
            }
        });
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &process, [this] { withdraw(); });
        timeout.start(5000);
        QStringList args;
        if (program.endsWith("/avahi-publish"))
            args << QStringLiteral("-a");
        args << QStringLiteral("-R") << QStringLiteral("kobalt.local") << address;
        process.start(program, args, QIODevice::ReadOnly);
    }

    ~Hostname()
    {
        if (process.state() == QProcess::NotRunning)
            return;
        process.blockSignals(true);
        mainthread::blocking("Withdraw transfer hostname");
        withdraw();
        if (!process.waitForFinished(300) && process.state() != QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(300);
        }
    }

private:
    void withdraw()
    {
        timeout.stop();
        withdrawn = true;
        if (process.state() != QProcess::NotRunning)
            process.terminate();
    }

    QTimer timeout;
    QProcess process;
    bool withdrawn = false;
};
#else
struct Hostname
{
    void start(const QString &, std::function<void(bool)>) { }
};
#endif
} // namespace kobalt::library::transfer
