#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace kobalt::update {
struct Package
{
    QString tag, filename;
    QByteArray sha256;
    qint64 size = 0;
};

bool newerRelease(const QString &tag, const QString &installed);
bool readManifest(const QByteArray &bytes, const QString &tag, int qtMajor, QJsonObject &files);
} // namespace kobalt::update
