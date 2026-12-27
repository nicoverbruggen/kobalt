#include "ota.h"
#ifdef KOBALT_READER_TRIAL_CA
#  include "hosts/shared/trial_ca.h"
#endif
#include "support/main_thread.h"
#include <QBuffer>
#include <QEventLoop>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>

namespace kobalt::readerota {
namespace {
// Keep both requests on the configured HTTPS origin. A redirect, partial
// response or a response larger than the declared limit fails the transfer.
bool fetch(const QUrl &url, QIODevice &output, qint64 limit, const Progress &progress = {})
{
    mainthread::blocking("Fetch reader update on worker");
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty())
        return false;
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
#ifdef KOBALT_READER_TRIAL_CA
    if (!configureReaderTrialRequest(request))
        return false;
#endif
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(30000);
    auto *reply = manager.get(request);
    // Give Qt room to queue several reads while we drain 64 KiB at a time.
    // With a single chunk of buffering, large HTTPS downloads can stall
    // just before the last bytes until the server closes the connection.
    reply->setReadBufferSize(1024 * 1024);
    QEventLoop loop;
    QTimer interrupt;
    QObject::connect(&interrupt, &QTimer::timeout, &loop, [reply] {
        if (QThread::currentThread()->isInterruptionRequested())
            reply->abort();
    });
    interrupt.start(250);
    const qint64 total = limit;
    if (progress)
        progress(UpdateStep::Download, 0, total);
    const auto drain = [&] {
        while (reply->bytesAvailable()) {
            const auto part = reply->read(65536);
            if (part.isEmpty() || part.size() > limit || output.write(part) != part.size())
                return false;
            limit -= part.size();
            if (progress)
                progress(UpdateStep::Download, total - limit, total);
        }
        return true;
    };
    QObject::connect(reply, &QIODevice::readyRead, &loop, [&] {
        if (!drain())
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    if (!reply->isFinished())
        loop.exec();
    return reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
            && !QThread::currentThread()->isInterruptionRequested() && drain();
}
} // namespace

QByteArray fetchFeed(const QUrl &feed)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    return fetch(feed, buffer, 65536) ? buffer.data() : QByteArray();
}

bool downloadRelease(const Installation &app, const QUrl &feed, const Release &release,
                     const Progress &progress)
{
    mainthread::blocking("Download reader update");
    const auto url = feed.resolved(QUrl("packages/" + release.file));
    if (!reclaim(app) || QStorageInfo(app.home).bytesAvailable() < release.size + 8 * 1024 * 1024)
        return false;
    // Kindle storage can reject writes once the open file has been unlinked.
    QFile archive(app.downloadPath());
    if (!archive.open(QIODevice::ReadWrite | QIODevice::NewOnly))
        return false;
    const bool staged = fetch(url, archive, release.size, progress) && archive.flush()
            && stage(app, archive, release, progress);
    archive.remove();
    return staged;
}
} // namespace kobalt::readerota
