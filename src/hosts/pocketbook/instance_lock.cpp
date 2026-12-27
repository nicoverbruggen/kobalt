#include "instance_lock.h"
#include <QAbstractSocket>
#include <QDeadlineTimer>
#include <QLocalSocket>
#include <QThread>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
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

namespace {
int inheritedSocket()
{
    const auto parts = qgetenv("KOBALT_PB_RESTART").split(':');
    if (parts.size() != 2 || parts[0].toInt() != getpid())
        return -1;
    const auto fd = parts[1].toInt();
    return fd > STDERR_FILENO ? fd : -1;
}
} // namespace

bool InstanceLock::passToRestart() const
{
    if (!owner || !owner->isListening())
        return false;
    const int fd = int(owner->socketDescriptor());
    const int flags = fcntl(fd, F_GETFD);
    return fd > STDERR_FILENO && flags >= 0
            && qputenv("KOBALT_PB_RESTART",
                       QByteArray::number(getpid()) + ':' + QByteArray::number(fd))
            && fcntl(fd, F_SETFD, flags & ~FD_CLOEXEC) == 0;
}

bool InstanceLock::ownsRestartSocket() const
{
    const auto fd = inheritedSocket();
    sockaddr_un address{};
    socklen_t size = sizeof(address);
    int listener = 0;
    socklen_t length = sizeof(listener);
    if (fd < 0 || getsockname(fd, reinterpret_cast<sockaddr *>(&address), &size) != 0
        || address.sun_family != AF_UNIX || address.sun_path[0] != 0
        || size <= offsetof(sockaddr_un, sun_path) + 1 || size > sizeof(address)
        || getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &listener, &length) != 0 || !listener)
        return false;
    const auto bytes = int(size - offsetof(sockaddr_un, sun_path) - 1);
    return QByteArray(address.sun_path + 1, bytes) == name.toUtf8();
}

bool InstanceLock::adoptRestartSocket()
{
    if (!ownsRestartSocket())
        return false;
    const auto fd = inheritedSocket();
    qunsetenv("KOBALT_PB_RESTART");
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) != 0)
        return false;
    owner.emplace();
    owner->setSocketOptions(QLocalServer::AbstractNamespaceOption);
    return owner->listen(fd);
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
                    break;
            }
            // The profile owner can finish closing between connect and reply.
            // Reprobe before choosing a runtime. Never retry a rejected book.
            const auto response = previous.canReadLine() ? previous.readLine() : QByteArray();
            if (response == "closing\n"
                || (response.isEmpty() && previous.state() == QLocalSocket::UnconnectedState)) {
                QThread::msleep(25);
                continue;
            }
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
                                  std::function<void()> closeWindow, std::function<bool()> activate,
                                  std::function<bool()> closing)
{
    const auto acceptRequests = [this, &context, openBook, closeWindow, activate, closing] {
        while (auto *peer = owner->nextPendingConnection()) {
            if (peerProcess(*peer) <= 0) {
                peer->deleteLater();
                continue;
            }
            constexpr int requestLimit = 8192;
            peer->setReadBufferSize(requestLimit);
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            const auto request = [this, peer, openBook, closeWindow, activate, closing] {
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
                if (closing && closing()) {
                    peer->write("closing\n");
                    peer->disconnectFromServer();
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
