#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>

class QIODevice;

namespace kobalt::kosync {
// KOReader hashes 1 KiB samples at exponentially spaced offsets, not the whole archive.
QByteArray documentDigest(QIODevice &file);
QByteArray filenameDigest(const QString &path);

struct Progress
{
    QString position, device, deviceId;
    double percentage = 0;
    qint64 timestamp = 0;
    bool found = false;
};

bool parseProgress(const QJsonObject &object, Progress *progress);

// What KOReader's opt-in "Send document metadata" adds to an upload. The
// official server ignores it; other servers can show the book with it.
struct Metadata
{
    QString filename, title, authors;
};

// A failed fetch never reaches this reconciler. A remote choice must be
// acknowledged before any local position can be uploaded.
class Reconciler
{
public:
    enum class Action { Current, Upload, Choose, Compare };
    Action observe(const Progress &remote, const QString &position, const QString &deviceId,
                   bool smartSync = false);

    // Record a comparison only once the reader has finished it. A cancelled
    // comparison must not change the baseline for the next sync.
    void offer(const Progress &remote)
    {
        observed_ = pending_ = remote;
        keptLocal_ = false;
    }

    bool pending() const { return pending_.found; }

    bool needsSync(const QString &position) const
    {
        return !position.isEmpty() && position != uploaded_;
    }

    Progress candidate() const { return pending_; }

    QJsonObject deferredBaseline() const;

    void keepLocal()
    {
        pending_ = {};
        uploaded_.clear();
        keptLocal_ = true;
    }

    void acceptRemote(const QString &position)
    {
        pending_ = {};
        uploaded_ = position;
    }

    void uploaded(const QString &position)
    {
        uploaded_ = position;
        keptLocal_ = false;
    }

private:
    Progress observed_, pending_;
    QString uploaded_;
    bool keptLocal_ = false;
};

namespace detail {
bool hexDigest(const QByteArray &value);
// Validate the original position before shortening it for upload.
bool validUpload(const Progress &progress);
QJsonObject encodeProgress(const QByteArray &document, const Progress &progress,
                           const QString &device, const QString &deviceId,
                           const Metadata *metadata);
bool acknowledgesProgress(const QJsonObject &response, const QByteArray &document);
bool missingProgress(const QJsonObject &response);
} // namespace detail
} // namespace kobalt::kosync
