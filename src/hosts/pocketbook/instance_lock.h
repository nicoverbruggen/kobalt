#pragma once
#include <QLocalServer>
#include <functional>
#include <optional>

namespace kobalt::pocketbook {
enum class ProfileClaim { Owner, Forwarded, Failed, Available };

// Keep the lock alive until the window has destroyed its profile writers.
class InstanceLock
{
public:
    explicit InstanceLock(const QByteArray &version, const QString &socketName = {});

    // Try the existing owner before opening an InkView screen. Available
    // means the caller must still claim the profile after starting Qt.
    ProfileClaim forward(const QString &book) const;
    ProfileClaim claimProfile(const QString &book);

    // Keep the abstract listener alive in this process only, across exec.
    // The replacement checks its identity before it opens InkView.
    bool passToRestart() const;
    bool ownsRestartSocket() const;
    bool adoptRestartSocket();

    // Bind once after claiming ownership. The callbacks expire with the context.
    void handleRequests(QObject &context, std::function<bool(const QString &)> openBook,
                        std::function<void()> closeWindow, std::function<bool()> activate,
                        std::function<bool()> closing = {});

private:
    const QByteArray activation;
    const QString name;
    std::optional<QLocalServer> owner;
};
} // namespace kobalt::pocketbook
