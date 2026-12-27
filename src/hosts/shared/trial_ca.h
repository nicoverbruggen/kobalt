#pragma once
#include <QNetworkRequest>
#include <QSslConfiguration>
#include <QSslSocket>

namespace kobalt {
inline bool configureReaderTrialRequest(QNetworkRequest &request)
{
    const QUrl feed(QStringLiteral(KOBALT_READER_UPDATE_URL));
    const auto url = request.url();
    if (url.scheme() != "https" || url.authority() != feed.authority())
        return false;
    static constexpr char pem[] =
#include "reader_trial_ca.inc"
            ;
    const auto certificates = QSslCertificate::fromData(QByteArray(pem), QSsl::Pem);
    if (certificates.size() != 1)
        return false;
    auto config = request.sslConfiguration();
    config.setCaCertificates(certificates);
    config.setPeerVerifyMode(QSslSocket::VerifyPeer);
    request.setSslConfiguration(config);
    return true;
}
} // namespace kobalt
