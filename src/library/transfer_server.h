#pragma once
#include <QObject>
#include <QString>
#include <functional>

namespace kobalt::library {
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
    void start(const QString &ipv4, const QString &directory, const QString &requiredMount = {});
    void stop();

private:
    class Worker;
    Worker *worker = nullptr;
};
} // namespace kobalt::library
