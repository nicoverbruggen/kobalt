#pragma once
#include "platform/api/sync_network.h"
#include <QObject>
#include <QPointer>

namespace kobalt {
class DictionaryManager;

namespace reader {
class DictionariesPage;

// Transfer ownership stays with the host. A rebuilt page can reattach to an active download.
class DictionarySettings final : public QObject
{
public:
    ~DictionarySettings() override { detach(); }

    void attach(DictionariesPage &page, DictionaryManager *manager, const QString &language,
                SyncNetworkFactory network, SyncNetworkFactory wifiFallback,
                std::function<void()> changed = {});
    void detach();

private:
    std::unique_ptr<SyncNetwork> dictionaryNetwork;
    QPointer<DictionariesPage> settingsPage;
    QMetaObject::Connection transferChanged, transferProgress, offerWifi;
};
} // namespace reader
} // namespace kobalt
