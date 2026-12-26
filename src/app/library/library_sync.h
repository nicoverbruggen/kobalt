#pragma once
#include "sync/sync_coordinator.h"
#include <QNetworkAccessManager>

namespace kobalt {
struct ReaderHostServices;

namespace reader {
class SettingsPanel;
class KosyncPage;
} // namespace reader

namespace library {
// Only account requests are made here. Progress and annotation transfers belong to the reader.
class LibrarySync final : public QObject
{
public:
    LibrarySync(const QString &path, const ReaderHostServices &host, reader::SettingsPanel &panel,
                reader::KosyncPage &page);
    ~LibrarySync() override;
    void prepareForSleep();

private:
    reader::SettingsPanel &panel;
    reader::KosyncPage &page;
    std::unique_ptr<QNetworkAccessManager> http;
    kosync::Client client;
    kosync::SyncCoordinator coordinator;
    void refresh();
    void status(const QString &message);
    void saved(bool ok);
    void detect();
    void login();
    void confirmAnnotations();
};
} // namespace library
} // namespace kobalt
