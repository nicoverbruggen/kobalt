#pragma once
#include "platform/api/update_channel.h"
#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace kobalt::update {
struct Package
{
    QString tag, filename;
    QByteArray sha256;
    qint64 size = 0;
    int buildNumber = 0;
};

// Zero identifies packages produced before build numbers. Negative means malformed.
int packageBuildNumber(const QJsonObject &metadata);
bool acceptsTag(UpdateChannel channel, const QString &tag, bool emergency = false);
bool newerPackage(const QString &tag, int offered, const QString &installed, int current);
bool newerRelease(const QString &tag, const QString &installed);
bool readManifest(const QByteArray &bytes, const QString &tag, int qtMajor, QJsonObject &files,
                  int *buildNumber = nullptr);
} // namespace kobalt::update
