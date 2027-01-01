#pragma once
#include <QImage>
#include <QMap>
#include <QObject>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt::library {
class Store;

// Value snapshot for a worker. No live catalogue or UI objects cross threads.
struct TransferCatalog
{
    struct Entry
    {
        QString title, author, cover;
        qint64 size = 0, modified = 0;
        bool hidden = false;
    };

    // Public hosts may offer their Books directory above the upload folder.
    QString booksDirectory;
    QMap<QString, Entry> entries;
    // Optional read-only lookup on the transfer worker for an eligible file.
    std::function<void(const QString &, Entry &)> lookup;
    // A platform may have another cache keyed by file attributes. Never
    // invoke an opening, scanning or cover-generation path on a miss.
    std::function<QImage(const QString &, qint64, qint64)> cachedCover;
};

TransferCatalog transferCatalog(const Store &store, const QString &directory);

struct TransferStatus
{
    // Only qrUrl contains the random session credential. Never log it or code.
    QString url, qrUrl, code;
    QString receiving;
    int received = 0;
    qint64 bytes = 0;
    bool stopped = false;
    bool failed = false;
    bool expired = false;
    QString localUrl;
    // The worker and confirmation race to close this one upload. A delayed
    // confirmation must never cancel a newer upload, even of the same file.
    std::shared_ptr<std::atomic_bool> uploadActive;
};

// One session at a time. Notifications run on the owner's thread. Wait for
// stopped before handing off storage. stop() discards the incomplete file.
class TransferServer final : public QObject
{
public:
    explicit TransferServer(QObject *parent = nullptr);
    ~TransferServer() override;

    std::function<void(const TransferStatus &)> changed;
    // A removable storage host can require an existing writable mount.
    void start(const QString &ipv4, const QString &directory, const QString &requiredMount = {},
               TransferCatalog catalog = {});
    enum class StopReason { Interrupted, EndedByUser };
    void stop(StopReason reason = StopReason::Interrupted);

private:
    class Worker;
    Worker *worker = nullptr;
};
} // namespace kobalt::library
