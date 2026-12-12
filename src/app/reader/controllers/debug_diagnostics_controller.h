#pragma once
#include <QObject>
#include <QStringList>
#include <functional>

namespace kobalt {
struct ReaderDevelopment;

namespace storage {
struct Paths;
}

namespace reader {
class Connections;
class SettingsPanel;

// Create one controller per Debug page. Destroy it before tearing down the panel.
// The reader owns the radio services and handles eviction as part of closing.
class DebugDiagnosticsController final : public QObject
{
public:
    DebugDiagnosticsController(SettingsPanel &panel, const storage::Paths &paths,
                               const ReaderDevelopment &development, Connections &connections,
                               std::function<void(bool allBooks)> askCacheEviction);
    void show(bool debugMode);

private:
    void refreshFacts();

    SettingsPanel *const settings;
    const QString profile;
    const QStringList caches;
};
} // namespace reader
} // namespace kobalt
