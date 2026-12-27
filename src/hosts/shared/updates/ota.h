#pragma once
#include "platform/api/reader_update.h"
#include "platform/api/sync_network.h"
#include <QDir>
#include <QFile>
#include <QUrl>
#include <QPalette>

class QWidget;

namespace kobalt::readerota {
enum class Target { PocketBook, Kindle };

struct Release
{
    QString version;
    int build = 0;
    qint64 size = 0;
    QByteArray sha256;
    QString file;
};

// Missing metadata means a release that requires a manual installation.
bool selectRelease(const QByteArray &json, UpdateChannel channel, int installed, Release &result,
                   Target target = Target::PocketBook);

struct Installation
{
    QDir home;
    int base;
    int installed;
    QString slot;
    Target target = Target::PocketBook;
    QString profile() const;
    QString directory() const;
    QString downloadPath() const;
    QString runtime() const;
};

// The original reader dispatches cold launches. A candidate confirms after the
// platform plugin, assets and fonts load, before any profile migration.
bool selectRuntime(const Installation &base, QString &slot, int *build = nullptr,
                   bool restarting = false);
bool checkProfile(const Installation &running, bool &record);
bool schedule(const Installation &running, int build);
bool abortTrial(const Installation &trial, QString &previous);
// Only the launch which promotes a pending slot can announce an update.
bool confirm(const Installation &running, bool *updated = nullptr);
bool readyForProfile(const Installation &running, const QUrl &feed, bool &updated);
bool reclaim(const Installation &running);
// GUI thread only, including the completion queued after a worker exits.
bool transferActive();
void cancelTransfers();
enum class UpdateStep { Download, Verify, Unpack, Install };
using Progress = std::function<void(UpdateStep, qint64 completed, qint64 total)>;
bool stage(const Installation &running, QFile &archive, const Release &release,
           const Progress &progress = {});
QByteArray fetchFeed(const QUrl &feed);
bool downloadRelease(const Installation &app, const QUrl &feed, const Release &release,
                     const Progress &progress);
using Restart = std::function<void(int, std::function<void()>)>;
CheckForUpdate updater(QWidget *host, const Installation &app, const QUrl &feed,
                       SyncNetworkFactory network, std::function<QPalette()> palette,
                       Restart restart = {});
} // namespace kobalt::readerota
