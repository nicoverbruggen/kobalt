#pragma once
#include "progress.h"
#include "platform/api/update_channel.h"
#include "manifest.h"
#include <functional>
#include <QIODevice>
#include <QUrl>
#include <QNetworkAccessManager>

namespace kobalt::update {
// Run on a worker with an event dispatcher. All writes are to caller-owned staging.
class Download
{
public:
    Download(int qtMajor, std::function<bool()> available = {});
    bool check(const QString &installed, Package &release, QString &error,
               UpdateChannel channel = UpdateChannel::Beta, int installedBuild = 0);
    bool fetch(QIODevice &destination, QString &error, const Progress &progress = {});

#ifdef KOBALT_OTA_FIXTURE
    void useFixture(quint16 port, bool trial = false);
    void useDeviceFixture();
#endif

    bool transferFailed() const { return networkFailure; }

private:
    bool networkFailure = false;
    bool get(QUrl url, QIODevice &sink, qint64 limit, QString &error, const Progress &progress = {},
             bool emergencyCapable = false);
    QUrl assetUrl(const QString &tag, const QString &filename) const;
    const std::function<bool()> available;
    Package verified;
    QNetworkAccessManager network;
    const int qtMajor;
    QUrl releases, assets;
    QUrl channelApi, selectedAsset;
    int silenceLimit = 180000;
};
} // namespace kobalt::update
