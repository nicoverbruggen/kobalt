#include "download.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QTimer>
#include <QRegularExpression>
#include <utility>

namespace kobalt::update {
bool hasUpdateApi()
{
    return sizeof(KOBALT_UPDATE_API_URL) > 1;
}

static bool trialUrl(const QUrl &url)
{
    return url.path().split('/').contains(QStringLiteral("trial"));
}

bool hasTrialApi()
{
    return trialUrl(QUrl(QStringLiteral(KOBALT_UPDATE_API_URL)));
}

Download::Download(int major, std::function<bool()> permit)
    : available(std::move(permit)),
      qtMajor(major),
      releases(QStringLiteral("https://api.github.com/repos/nicoverbruggen/kobalt/releases")),
      assets(QStringLiteral("https://github.com/nicoverbruggen/kobalt/releases/download/")),
      channelApi(QStringLiteral(KOBALT_UPDATE_API_URL))
{
}

#ifdef KOBALT_OTA_FIXTURE
void Download::useDeviceFixture()
{
    releases = QUrl(QStringLiteral("https://sync.fixture.test:8443/ota/releases"));
    assets = QUrl(QStringLiteral("https://sync.fixture.test:8443/ota/download/"));
}

void Download::useFixture(quint16 port, bool trial)
{
    const auto origin = QStringLiteral("http://127.0.0.1:%1").arg(port);
    if (!trial)
        releases = QUrl(origin + "/releases");
    assets = QUrl(origin + "/download/");
    channelApi = QUrl(origin + (trial ? "/ota/trial/example" : "/ota"));
    const int limit = qgetenv("KOBALT_TEST_SILENCE_LIMIT").toInt();
    if (limit > 0)
        silenceLimit = limit;
}
#endif

QUrl Download::assetUrl(const QString &tag, const QString &filename) const
{
    return assets.resolved(QUrl(tag + '/' + filename));
}

bool Download::get(QUrl url, QIODevice &sink, qint64 limit, QString &error,
                   const Progress &progress, bool emergencyCapable)
{
    networkFailure = false;
    // A trial uses only its compiled server. The build checks local HTTP addresses.
    const bool trial = trialUrl(channelApi);
    for (int hop = 0; hop <= 5; ++hop) {
        const auto &origin = trial ? channelApi : releases;
        const bool sameOrigin = url.scheme() == origin.scheme() && url.host() == origin.host()
                && url.port() == origin.port();
        if (!sameOrigin && (trial || url.scheme() != "https")) {
            error = QStringLiteral("Insecure update redirect");
            return false;
        }
        if (available && !available()) {
            error = QStringLiteral("Device storage is no longer available");
            return false;
        }
        QNetworkRequest request(url);
        if (!hop && emergencyCapable)
            request.setRawHeader("X-Kobalt-Emergency", "1");
        request.setRawHeader("User-Agent", "Kobalt-Kobo-Updater");
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
#endif
        auto *reply = network.get(request);
        reply->setReadBufferSize(65536);
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        qint64 written = 0;
        const auto drain = [&] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            while (reply->bytesAvailable() > 0) {
                const auto bytes = reply->read(65536);
                if (bytes.isEmpty())
                    break;
                // The limit is for silence. A slow download can take longer.
                timer.start();
                if (status != 200)
                    continue;
                if (bytes.size() > limit - written || sink.write(bytes) != bytes.size()) {
                    error = QStringLiteral(
                            "Update transfer exceeds its limit or staging write failed");
                    reply->abort();
                    break;
                }
                written += bytes.size();
                if (progress)
                    progress(Phase::Download, written, limit);
            }
        };
        QObject::connect(reply, &QIODevice::readyRead, &loop, drain);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
            networkFailure = true;
            error = QStringLiteral("Update transfer timed out");
            reply->abort();
        });
        // USB can take ownership while the server is silent.
        QTimer storage;
        if (available) {
            QObject::connect(&storage, &QTimer::timeout, &loop, [&] {
                if (!available()) {
                    error = QStringLiteral("Device storage is no longer available");
                    reply->abort();
                }
            });
            storage.start(250);
        }
        timer.start(silenceLimit);
        if (!reply->isFinished())
            loop.exec();
        if (error.isEmpty())
            drain();
        const auto redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (error.isEmpty() && reply->error() != QNetworkReply::NoError) {
            networkFailure = true;
            error = reply->errorString();
        }
        delete reply;
        if (!error.isEmpty())
            return false;
        if (status >= 300 && status < 400 && !redirect.isEmpty()) {
            url = url.resolved(redirect);
            continue;
        }
        if (status == 200)
            return true;
        error = QStringLiteral("Unexpected update HTTP status %1").arg(status);
        return false;
    }
    error = QStringLiteral("Too many update redirects");
    return false;
}

bool Download::check(const QString &installed, Package &release, QString &error,
                     UpdateChannel channel, int installedBuild)
{
    release = {};
    verified = {};
    selectedAsset = QUrl();
    error.clear();
    if (channelApi.isEmpty() || (qtMajor != 5 && qtMajor != 6)) {
        error = QStringLiteral("Kobo update verification is not configured");
        return false;
    }
    const bool trial = trialUrl(channelApi);
    if (trial != (channel == UpdateChannel::Trial)) {
        error = QStringLiteral("Invalid update channel for this build");
        return false;
    }
    const auto name = QStringLiteral("Kobalt-qt%1.zip").arg(qtMajor);
    const QString channelName = trial           ? QStringLiteral("trial")
            : channel == UpdateChannel::Stable  ? QStringLiteral("stable")
            : channel == UpdateChannel::Nightly ? QStringLiteral("nightly")
                                                : QStringLiteral("beta");
    QUrl endpoint = channelApi;
    endpoint.setPath(channelApi.path() + '/' + channelName + QStringLiteral("/qt%1").arg(qtMajor));
    QBuffer body;
    body.open(QIODevice::ReadWrite);
    const bool emergencyCapable =
            channel == UpdateChannel::Stable || channel == UpdateChannel::Beta;
    if (!get(endpoint, body, 8192, error, {}, emergencyCapable))
        return false;
    const auto feed = QJsonDocument::fromJson(body.data()).object();
    const auto source = feed.value("source").toString();
    if (source == "none")
        return true;
    if (trial && source != "upload") {
        error = QStringLiteral("Invalid trial update source");
        return false;
    }
    const bool emergency = feed.contains("emergencyChannel");
    if (emergency
        && (!emergencyCapable || source != "upload"
            || feed.value("emergencyChannel").toString() != channelName)) {
        error = QStringLiteral("Invalid emergency update channel");
        return false;
    }
    const bool upload =
            source == "upload" && (trial || channel == UpdateChannel::Nightly || emergency);
    if (upload || (source == "github" && feed.contains("tag"))) {
        const auto tag = feed.value("tag").toString();
        const auto size = feed.value("size").toDouble(-1);
        const auto hex = feed.value("sha256").toString().toLatin1();
        const auto digest = QByteArray::fromHex(hex);
        const int number = packageBuildNumber(feed);
        if (number < 0 || ((trial || emergency) && !number)
            || feed.value("target").toString() != QStringLiteral("qt%1").arg(qtMajor)
            || ((upload || !hex.isEmpty()) && (digest.size() != 32 || digest.toHex() != hex))
            || !acceptsTag(channel, tag, emergency) || size <= 0 || size > 512 * 1024 * 1024
            || size != qint64(size)) {
            error = QStringLiteral("Invalid update release details");
            return false;
        }
        if (upload) {
            const auto path = feed.value("path").toString();
            static const QRegularExpression downloadPath(
                    QStringLiteral("^/test-builds/[0-9a-f]{48}/[a-zA-Z0-9_.-]+\\.zip\\z"),
                    QRegularExpression::CaseInsensitiveOption);
            if (!downloadPath.match(path).hasMatch()) {
                error = QStringLiteral("Invalid update download path");
                return false;
            }
            selectedAsset = endpoint.resolved(QUrl(path));
        }
        if (newerPackage(tag, number, installed, installedBuild))
            verified = release = { tag, name, digest, qint64(size), number };
        return true;
    }
    if (source != "github") {
        error = QStringLiteral("Invalid update channel response");
        return false;
    }
    // Include published betas. GitHub's /latest endpoint excludes prereleases.
    // A rebuild can have a higher build number but a lower version. Pick
    // each group's winner first so a legacy asset cannot change which
    // numbered build wins as we page through the feed.
    Package numbered, legacy;
    for (int page = 1; page <= 100; ++page) {
        QUrl url = releases;
        url.setQuery(QStringLiteral("per_page=30&page=%1").arg(page));
        QBuffer body;
        body.open(QIODevice::ReadWrite);
        if (!get(url, body, 2 * 1024 * 1024, error))
            return false;
        const auto feed = QJsonDocument::fromJson(body.data());
        if (!feed.isArray()) {
            error = QStringLiteral("Invalid release list");
            return false;
        }
        for (const auto &item : feed.array()) {
            const auto entry = item.toObject();
            const auto tag = entry.value("tag_name").toString();
            if (!entry.value("draft").isBool() || entry.value("draft").toBool()
                || !acceptsTag(channel, tag)
                || (channel == UpdateChannel::Stable && entry.value("prerelease").toBool(true)))
                continue;
            for (const auto &file : entry.value("assets").toArray()) {
                const auto asset = file.toObject();
                if (asset.value("name").toString() != name)
                    continue;
                const auto size = asset.value("size").toDouble(-1);
                if (size <= 0 || size > 512 * 1024 * 1024 || size != qint64(size))
                    continue;
                const auto digest = asset.value("digest").toString();
                if (!digest.isEmpty() && (!digest.startsWith("sha256:") || digest.size() != 71))
                    continue;
                const auto hex = digest.mid(7).toLatin1();
                const auto hash = QByteArray::fromHex(hex);
                if (!digest.isEmpty() && (hash.size() != 32 || hash.toHex() != hex))
                    continue;
                static const QRegularExpression buildLabel(
                        QStringLiteral("^Build ([1-9][0-9]{0,9})\\z"));
                const auto match = buildLabel.match(asset.value("label").toString());
                bool valid = false;
                const int number = match.hasMatch() ? match.captured(1).toInt(&valid) : 0;
                if ((match.hasMatch() && (!valid || number > 2100000000))
                    || !newerPackage(tag, number, installed, installedBuild))
                    continue;
                auto &best = number ? numbered : legacy;
                if (best.tag.isEmpty() || number > best.buildNumber
                    || (number == best.buildNumber && newerRelease(tag, best.tag)))
                    best = { tag, name, hash, qint64(size), number };
            }
        }
        if (feed.array().size() < 30)
            break;
        if (page == 100) {
            error = QStringLiteral("Release list is too long");
            return false;
        }
    }
    release = numbered.tag.isEmpty() || newerRelease(legacy.tag, numbered.tag) ? legacy : numbered;
    if (release.tag.isEmpty())
        return true;
    verified = release;
    return true;
}

bool Download::fetch(QIODevice &destination, QString &error, const Progress &progress)
{
    error.clear();
    if (verified.tag.isEmpty()) {
        error = QStringLiteral("No verified update selected");
        return false;
    }
    if (destination.pos() != 0 || destination.size() != 0 || destination.isSequential()
        || !destination.isReadable() || !destination.isWritable()) {
        error = QStringLiteral("Invalid package staging file");
        return false;
    }
    if (progress)
        progress(Phase::Download, 0, verified.size);
    if (!get(selectedAsset.isEmpty() ? assetUrl(verified.tag, verified.filename) : selectedAsset,
             destination, verified.size, error, progress))
        return false;
    if (progress)
        progress(Phase::Verify, 0, 0);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (destination.size() != verified.size || !destination.seek(0)) {
        error = QStringLiteral("Invalid update archive size");
        return false;
    }
    QByteArray buffer(64 * 1024, '\0');
    while (!verified.sha256.isEmpty() && !destination.atEnd()) {
        if (available && !available()) {
            error = QStringLiteral("Device storage is no longer available");
            return false;
        }
        const auto count = destination.read(buffer.data(), buffer.size());
        if (count <= 0) {
            error = destination.errorString();
            return false;
        }
        hash.addData(QByteArray::fromRawData(buffer.constData(), int(count)));
    }
    if (!verified.sha256.isEmpty() && hash.result() != verified.sha256) {
        error = QStringLiteral("ZIP does not match the GitHub release asset");
        return false;
    }
    return destination.seek(0);
}
} // namespace kobalt::update
