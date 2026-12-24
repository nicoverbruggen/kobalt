#pragma once
#include "ui/controls/paging.h"
#include "ui/dialogs/choice_modal.h"
#include "dictionaries/manager.h"
#include "platform/api/sync_network.h"
#include <QWidget>
#include <QSet>
#include <QHash>
#include <QPointer>
class QLabel;

namespace kobalt::ui {
class PagerBar;
class ChoiceModal;
} // namespace kobalt::ui

namespace kobalt::reader {
class DictionariesPage final : public QWidget
{
public:
    explicit DictionariesPage(QWidget *parent);
    ~DictionariesPage() override;
    int preferredHeight() const;
    void offerWifiDownload(const QString &id, std::unique_ptr<SyncNetwork> network);
    void setLanguage(const QString &language);
    void setCatalog(const QVector<DownloadDictionary> &entries);
    void setState(const QSet<QString> &installed, bool busy, DictionaryDownloadResult result,
                  const QSet<QString> &removing = {});
    void setStorage(const QHash<QString, qint64> &sizes, qint64 freeBytes,
                    const QString &selectedId = {});
    void setTransfer(const DictionaryTransfer &transfer);
    // Marks a requested download as failed when it could not start.
    void showDownloadFailure(const QString &id);
    std::function<void(const QString &)> installRequested, removeRequested;
    std::function<void()> cancelRequested;

protected:
    void hideEvent(QHideEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void startDownload(const QString &id);
    void redraw();
    void refreshStorage();
    void dismissConfirmation();
    QWidget *confirmationOwner();
    void showConfirmation();
    void askConfirmation(const DownloadDictionary &entry, bool removing);
    QVector<DownloadDictionary> entries;
    QSet<QString> installedIds, removingIds;
    QHash<QString, qint64> installedSizes;
    QString language, endedId, failedId, requestedId;
    DictionaryTransfer transfer;
    qint64 freeBytes = -1;
    bool working = false, stale = false;
    int page = 0;
    QWidget *list;
    QLabel *storage;
    ui::PagerBar *pager;
    QPointer<ui::ChoiceModal> confirmation;
    std::unique_ptr<SyncNetwork> wifi;
};
} // namespace kobalt::reader
