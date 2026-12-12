#include "instance_lock.h"
#include <QAbstractSocket>
#include <QDeadlineTimer>
#include <QLocalSocket>
#include <sys/socket.h>
#include <unistd.h>

namespace kobalt::pocketbook {
ProfileClaim InstanceLock::claimProfile(const QString &book)
{
    const QString name = QStringLiteral("kobalt-pocketbook-%1").arg(geteuid());
    owner.setSocketOptions(QLocalServer::AbstractNamespaceOption);
    QDeadlineTimer deadline(10000);
    while (!deadline.hasExpired()) {
        if (owner.listen(name))
            return ProfileClaim::Owner;
        if (owner.serverError() != QAbstractSocket::AddressInUseError)
            return ProfileClaim::Failed;
        QLocalSocket previous;
        previous.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
        previous.connectToServer(name);
        if (!previous.waitForConnected(deadline.remainingTime())) {
            // The previous reader may have finished between listen and connect.
            if (previous.error() == QLocalSocket::ServerNotFoundError
                || previous.error() == QLocalSocket::ConnectionRefusedError)
                continue;
            return ProfileClaim::Failed;
        }
        if (!book.isEmpty()) {
            previous.write("open " + book.toUtf8().toBase64() + '\n');
            while (!previous.canReadLine()) {
                if (!previous.waitForReadyRead(deadline.remainingTime()))
                    return ProfileClaim::Failed;
            }
            return previous.readLine() == "accepted\n" ? ProfileClaim::Forwarded
                                                       : ProfileClaim::Failed;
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
                                  std::function<void()> closeWindow)
{
    const auto acceptRequests = [this, &context, openBook, closeWindow] {
        while (auto *peer = owner.nextPendingConnection()) {
            ucred credentials{};
            socklen_t length = sizeof(credentials);
            if (getsockopt(peer->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &length)
                        != 0
                || credentials.uid != geteuid()) {
                peer->deleteLater();
                continue;
            }
            constexpr int requestLimit = 8192;
            peer->setReadBufferSize(requestLimit);
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            const auto request = [peer, openBook, closeWindow] {
                if (!peer->canReadLine()) {
                    if (peer->bytesAvailable() >= requestLimit)
                        peer->abort();
                    return;
                }
                const auto line = peer->readLine();
                if (line == "close\n") {
                    closeWindow();
                } else {
                    const bool accepted = line.startsWith("open ")
                            && openBook(QString::fromUtf8(
                                    QByteArray::fromBase64(line.mid(5).trimmed())));
                    peer->write(accepted ? "accepted\n" : "failed\n");
                    peer->disconnectFromServer();
                }
            };
            QObject::connect(peer, &QLocalSocket::readyRead, &context, request);
            request();
        }
    };
    QObject::connect(&owner, &QLocalServer::newConnection, &context, acceptRequests);
}
} // namespace kobalt::pocketbook
