#include "dictionary_settings.h"
#include "app/reader/settings/pages/dictionaries_page.h"

namespace kobalt::reader {
void DictionarySettings::attach(DictionariesPage &page, DictionaryManager *manager,
                                const QString &language, SyncNetworkFactory network,
                                SyncNetworkFactory wifiFallback, std::function<void()> changed)
{
    detach();
    settingsPage = &page;
    auto *dictionarySettings = &page;
    dictionarySettings->setLanguage(language);
    const auto catalog = kobalt::DictionaryManager::catalog();
    dictionarySettings->setCatalog(catalog);
    auto updateDictionaries = [changed, manager, dictionarySettings, catalog,
                               previous = QSet<QString>{},
                               sizes = QHash<QString, qint64>{}]() mutable {
        QSet<QString> installed;
        for (const auto &entry : catalog)
            if (manager->installed(entry.id))
                installed.insert(entry.id);
        if (installed != previous) {
            sizes = manager->installedSizes();
            previous = installed;
        }
        dictionarySettings->setStorage(sizes, manager->availableBytes());
        const auto transfer = manager->transfer();
        dictionarySettings->setTransfer(transfer);
        dictionarySettings->setState(installed, manager->busy(), transfer.result,
                                     manager->removingIds());
        if (changed)
            changed();
    };
    dictionarySettings->installRequested = [this, manager, dictionarySettings, network,
                                            wifiFallback](const QString &id) {
        if (wifiFallback || !network) {
            manager->download(id);
            return;
        }
        if (!dictionaryNetwork)
            dictionaryNetwork = network();
        if (!dictionaryNetwork) {
            manager->download(id);
            return;
        }
        dictionaryNetwork->prepare(true,
                                   [guard = QPointer<DictionaryManager>(manager),
                                    page = QPointer<DictionariesPage>(dictionarySettings),
                                    id](bool ready) {
                                       if (guard && ready)
                                           guard->download(id);
                                       else if (page)
                                           page->showDownloadFailure(id);
                                   });
    };
    if (wifiFallback) {
        offerWifi =
                connect(manager, &DictionaryManager::downloadConnectionFailed, dictionarySettings,
                        [wifiFallback, dictionarySettings](const QString &id) {
                            dictionarySettings->offerWifiDownload(id, wifiFallback());
                        });
    }
    dictionarySettings->removeRequested = [manager, dictionarySettings,
                                           catalog](const QString &id) {
        QString error;
        if (!manager->remove(id, &error)) {
            QSet<QString> installed;
            for (const auto &entry : catalog)
                if (manager->installed(entry.id))
                    installed.insert(entry.id);
            dictionarySettings->setState(installed, manager->busy(), DictionaryDownloadResult::None,
                                         manager->removingIds());
        }
    };
    dictionarySettings->cancelRequested = [this, manager] {
        if (dictionaryNetwork)
            dictionaryNetwork->cancel();
        manager->cancel();
    };
    // The page's controls go with Settings, and the connection with them.
    transferProgress = connect(manager, &DictionaryManager::progressChanged, dictionarySettings,
                               [manager, dictionarySettings] {
                                   dictionarySettings->setTransfer(manager->transfer());
                               });
    transferChanged =
            connect(manager, &DictionaryManager::changed, dictionarySettings, updateDictionaries);
    updateDictionaries();
}

void DictionarySettings::detach()
{
    // A transfer can outlive a settings rebuild. Only release the old page.
    disconnect(transferChanged);
    disconnect(transferProgress);
    disconnect(offerWifi);
    if (settingsPage) {
        settingsPage->installRequested = {};
        settingsPage->removeRequested = {};
        settingsPage->cancelRequested = {};
        settingsPage.clear();
    }
}

} // namespace kobalt::reader
