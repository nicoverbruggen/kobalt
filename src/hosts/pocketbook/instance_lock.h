#pragma once
#include <QLocalServer>
#include <functional>

namespace kobalt::pocketbook {
enum class ProfileClaim { Owner, Forwarded, Failed };

// Keep the lock alive until the window has destroyed its profile writers.
class InstanceLock
{
public:
    // Before the event loop, forward an absolute book path to the owner.
    // An empty path asks the owner to close so this process can take over.
    ProfileClaim claimProfile(const QString &book);

    // Bind once after claiming ownership. Both callbacks expire with the context.
    void handleRequests(QObject &context, std::function<bool(const QString &)> openBook,
                        std::function<void()> closeWindow);

private:
    QLocalServer owner;
};
} // namespace kobalt::pocketbook
