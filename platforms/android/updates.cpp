#include "updates.h"
#include "update_url.h"
#include "support/strings.h"
#include <QCoreApplication>
#include <QJniObject>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>

namespace kobalt::android {
void checkAndroidUpdate(UpdateChannel channel, UpdateCheckMode, UpdateOffer done)
{
    const char *name = channel == UpdateChannel::Nightly ? "nightly"
            : channel == UpdateChannel::Stable           ? "stable"
                                                         : "beta";
    const QUrl endpoint(
            QStringLiteral("%1/%2/android")
                    .arg(QString::fromLatin1(nightlyBaseUrl), QString::fromLatin1(name)));
    auto *network = new QNetworkAccessManager(QCoreApplication::instance());
    QNetworkRequest request(endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(15000);
    auto *reply = network->get(request);
    constexpr int maxOffer = 16384;
    reply->setReadBufferSize(maxOffer + 1);
    QObject::connect(reply, &QIODevice::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > maxOffer)
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, network, [network, reply, endpoint, done] {
        network->deleteLater();
        const auto offer = QJsonDocument::fromJson(reply->read(maxOffer + 1)).object();
        const auto fail = [&] { done(strings::get("about.update_failed"), {}); };
        if (reply->error()
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            fail();
            return;
        }
        const auto source = offer.value("source").toString();
        const auto path = offer.value("path").toString();
        const auto digest = offer.value("sha256").toString();
        const auto package = offer.value("package").toString();
        const int version = offer.value("versionCode").toInt();
        const auto size = offer.value("size").toInteger();
        if (source == "none") {
            done(strings::get("about.update_current"), {});
            return;
        }
        static const QRegularExpression apkPath(
                QStringLiteral("\\A/test-builds/[a-f0-9]{48}/[A-Za-z0-9._-]+\\.apk\\z"),
                QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression checksum(QStringLiteral("\\A[a-f0-9]{64}\\z"));
        if ((offer.contains("buildNumber") && offer.value("buildNumber").toInt(-1) != version)
            || source != "upload" || offer.value("target") != QStringLiteral("android")
            || package.isEmpty() || !apkPath.match(path).hasMatch()
            || !checksum.match(digest).hasMatch() || size <= 0 || size > 512LL * 1024 * 1024
            || version <= 0) {
            fail();
            return;
        }
        if (version <= installedVersionCode || package != QString::fromLatin1(installedPackage)) {
            done(strings::get("about.update_current"), {});
            return;
        }
        const auto url = endpoint.resolved(QUrl(path)).toString();
        done(strings::get("about.android_update_offer").arg(version), [url, digest, size, version] {
            QNativeInterface::QAndroidApplication::context().callMethod<void>(
                    "downloadUpdate", QJniObject::fromString(url).object<jstring>(),
                    QJniObject::fromString(digest).object<jstring>(), jlong(size), jint(version));
        });
    });
}
} // namespace kobalt::android
