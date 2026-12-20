#pragma once
#include <QLocalServer>
#include <functional>

namespace kobalt::pocketbook {
enum class ProfileClaim { Owner, Forwarded, Failed };

// Keep the lock alive until the window has destroyed its profile writers.
class InstanceLock
{
public:
    explicit InstanceLock(const QByteArray &version, const QString &socketName = {});

    // An empty path means Applications. Ask the owner to resume before
    // falling back to the original close-and-replace handshake.
    ProfileClaim claimProfile(const QString &book);

    // Bind once after claiming ownership. The callbacks expire with the context.
    void handleRequests(QObject &context, std::function<bool(const QString &)> openBook,
                        std::function<void()> closeWindow, std::function<bool()> activate);

private:
    const QByteArray activation;
    const QString name;
    QLocalServer owner;
};
} // namespace kobalt::pocketbook
