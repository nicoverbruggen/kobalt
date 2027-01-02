#pragma once

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpSocket>
#include <QTemporaryDir>

namespace kobalt::test {
// A fresh HTTPS endpoint per test process. Only these clients trust its temporary certificate.
class KosyncServer
{
public:
    bool crossPoint = false;

    QString certificate() const { return directory.filePath("localhost.crt"); }

    QString url() const { return QString("https://localhost:%1").arg(server.serverPort()); }

    void start()
    {
        QFile config(directory.filePath("localhost.cnf"));
        if (!directory.isValid() || !config.open(QIODevice::WriteOnly))
            qFatal("Cannot create KOSync TLS fixture");
        config.write("[req]\ndistinguished_name=dn\nprompt=no\nx509_extensions=ext\n"
                     "[dn]\nCN=localhost\n[ext]\nsubjectAltName=DNS:localhost,IP:127.0.0.1\n"
                     "extendedKeyUsage=serverAuth\n");
        config.close();
        QFile key(directory.filePath("localhost.key"));
        QProcess openssl;
        openssl.start("openssl",
                      { "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                        "-config", config.fileName(), "-keyout", key.fileName(), "-out",
                        certificate() });
        if (!openssl.waitForFinished() || openssl.exitCode() || !key.open(QIODevice::ReadOnly))
            qFatal("Cannot generate KOSync test certificate: %s",
                   openssl.readAllStandardError().constData());
        auto tls = QSslConfiguration::defaultConfiguration();
        tls.setLocalCertificateChain(QSslCertificate::fromPath(certificate()));
        tls.setPrivateKey(QSslKey(&key, QSsl::Rsa));
        server.setSslConfiguration(tls);
        QObject::connect(&server, &QTcpServer::pendingConnectionAvailable, &server, [this] {
            auto *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket,
                             [this, socket] { respond(socket); });
            if (socket->bytesAvailable())
                respond(socket);
        });
        if (!server.listen(QHostAddress::LocalHost))
            qFatal("Cannot bind loopback KOSync server");
    }

private:
    QTemporaryDir directory;
    QHash<QByteArray, QByteArray> accounts{ { "reader", QByteArray(32, 'a') } };
    QHash<QPair<QByteArray, QString>, QJsonObject> positions;
    QSslServer server;

    void respond(QTcpSocket *socket)
    {
        const auto data = socket->peek(socket->bytesAvailable());
        const auto end = data.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const auto lines = data.left(end).split('\n');
        const auto request = lines.first().split(' ');
        QHash<QByteArray, QByteArray> headers;
        for (const auto &line : lines) {
            const auto colon = line.indexOf(':');
            if (colon > 0)
                headers.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
        }
        const auto length = headers.value("content-length").toInt();
        if (data.size() - end - 4 < length)
            return;
        socket->readAll();
        const auto body = QJsonDocument::fromJson(data.mid(end + 4, length)).object();
        const auto send = [socket](int status, QJsonObject answer) {
            const auto bytes = QJsonDocument(answer).toJson(QJsonDocument::Compact);
            socket->write(
                    "HTTP/1.1 " + QByteArray::number(status)
                    + " Response\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes);
            socket->disconnectFromHost();
        };
        const auto method = request.value(0), path = request.value(1);
        if (method == "POST" && path == "/users/create") {
            const auto user = body.value("username").toString();
            accounts.insert(user.toUtf8(), body.value("password").toString().toUtf8());
            return send(201, { { "username", user } });
        }
        const auto user = headers.value("x-auth-user");
        if (!accounts.contains(user) || accounts.value(user) != headers.value("x-auth-key"))
            return send(401, { { "message", "Unauthorized" } });
        if (method == "GET" && path == "/users/auth")
            return send(200, { { "authorized", "OK" } });
        if (method == "GET" && path.startsWith("/syncs/progress/")) {
            const auto row = positions.value(
                    { user, QString::fromLatin1(path.sliced(sizeof("/syncs/progress/") - 1)) });
            if (row.isEmpty())
                return send(404, { { "status", "not found" } });
            return send(200, row);
        }
        const bool replace = crossPoint && path == "/api/v1/progress";
        if (method == "PUT" && (path == "/syncs/progress" || replace)) {
            auto row = body;
            const auto doc = row.value("document").toString();
            row["timestamp"] = QDateTime::currentSecsSinceEpoch();
            // The test chapters have unambiguous, increasing percentages. CrossPoint
            // acknowledges earlier device writes but only stores an explicit rewind.
            const auto previous = positions.value({ user, doc });
            if (!crossPoint || replace
                || row.value("percentage").toDouble() >= previous.value("percentage").toDouble())
                positions.insert({ user, doc }, row);
            return send(200, { { "document", doc }, { "timestamp", row.value("timestamp") } });
        }
        send(404, {});
    }
};
} // namespace kobalt::test
