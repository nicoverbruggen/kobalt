#include "instance_lock.h"
#include <QAbstractSocket>
#include <QDeadlineTimer>
#include <QLocalSocket>
#include <sys/socket.h>
#include <unistd.h>

namespace kobalt::pocketbook {
namespace {
pid_t peerProcess(const QLocalSocket &peer)
{
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    if (getsockopt(peer.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0
        || credentials.uid != geteuid())
        return -1;
    return credentials.pid;
}
} // namespace

// After an upgrade, Applications should start the newly installed reader.
InstanceLock::InstanceLock(const QByteArray &version, const QString &socketName)
    : activation("activate " + version + '\n'),
      name(socketName.isEmpty() ? QStringLiteral("kobalt-pocketbook-%1").arg(geteuid())
                                : socketName)
{
}

ProfileClaim InstanceLock::claimProfile(const QString &book)
{
    owner.emplace();
    owner->setSocketOptions(QLocalServer::AbstractNamespaceOption);
    if (owner->listen(name))
        return ProfileClaim::Owner;
    if (owner->serverError() != QAbstractSocket::AddressInUseError)
        return ProfileClaim::Failed;
    // Another launch can win between the initial probe and the first listen.
    const auto result = forward(book);
    if (result != ProfileClaim::Available)
        return result;
    return owner->listen(name) ? ProfileClaim::Owner : ProfileClaim::Failed;
}

ProfileClaim InstanceLock::forward(const QString &book) const
{
    QDeadlineTimer deadline(10000);
    pid_t declined = -1;
    while (!deadline.hasExpired()) {
        QLocalSocket previous;
        previous.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
        previous.connectToServer(name);
        if (!previous.waitForConnected(deadline.remainingTime())) {
            if (previous.error() == QLocalSocket::ServerNotFoundError
                || previous.error() == QLocalSocket::ConnectionRefusedError)
                return ProfileClaim::Available;
            return ProfileClaim::Failed;
        }
        const auto pid = peerProcess(previous);
        if (pid <= 0)
            return ProfileClaim::Failed;
        if (pid != declined) {
            previous.write(book.isEmpty() ? activation : "open " + book.toUtf8().toBase64() + '\n');
            while (!previous.canReadLine()) {
                if (!previous.waitForReadyRead(deadline.remainingTime()))
                    return ProfileClaim::Failed;
            }
            const auto response = previous.readLine();
            if (response == "accepted\n")
                return ProfileClaim::Forwarded;
            // Older readers reject unknown commands. Only an explicit
            // refusal from this same process permits an Applications takeover.
            if (!book.isEmpty() || response != "failed\n")
                return ProfileClaim::Failed;
            declined = pid;
            continue;
        }
        previous.write("close\n");
        if (!previous.waitForBytesWritten(deadline.remainingTime()))
            return ProfileClaim::Failed;
        if (previous.state() != QLocalSocket::UnconnectedState
            && !previous.waitForDisconnected(deadline.remainingTime()))
            return ProfileClaim::Failed;
    }
    return ProfileClaim::Failed;
}

void InstanceLock::handleRequests(QObject &context, std::function<bool(const QString &)> openBook,
                                  std::function<void()> closeWindow, std::function<bool()> activate)
{
    const auto acceptRequests = [this, &context, openBook, closeWindow, activate] {
        while (auto *peer = owner->nextPendingConnection()) {
            if (peerProcess(*peer) <= 0) {
                peer->deleteLater();
                continue;
            }
            constexpr int requestLimit = 8192;
            peer->setReadBufferSize(requestLimit);
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            const auto request = [this, peer, openBook, closeWindow, activate] {
                if (!peer->canReadLine()) {
                    if (peer->bytesAvailable() >= requestLimit)
                        peer->abort();
                    return;
                }
                const auto line = peer->readLine();
                if (line == "close\n") {
                    closeWindow();
                    return;
                }
                bool accepted = false;
                if (line == activation)
                    accepted = activate();
                else if (line.startsWith("open "))
                    accepted = openBook(
                            QString::fromUtf8(QByteArray::fromBase64(line.mid(5).trimmed())));
                peer->write(accepted ? "accepted\n" : "failed\n");
                peer->disconnectFromServer();
            };
            QObject::connect(peer, &QLocalSocket::readyRead, &context, request);
            request();
        }
    };
    QObject::connect(&*owner, &QLocalServer::newConnection, &context, acceptRequests);
}
} // namespace kobalt::pocketbook
