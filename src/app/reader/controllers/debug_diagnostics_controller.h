#pragma once
#include <QObject>
#include <QStringList>

namespace kobalt {
namespace storage {
struct Paths;
}

namespace reader {
class DebugPage;

// The page destroys this controller before its controls or bindings go away.
// Queued facts are delivered only to the controller that requested them.
class DebugDiagnosticsController final : public QObject
{
public:
    DebugDiagnosticsController(DebugPage &page, const storage::Paths &paths);
    void show(bool debugMode);
    void setDetailed(bool on);
    void clearLog();
    void refreshFacts();

private:
    DebugPage &page;
    const QString profile;
    const QStringList caches;
};
} // namespace reader
} // namespace kobalt
