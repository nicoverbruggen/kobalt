#pragma once
#include <QString>
#include <QPointer>
class QObject;

namespace kobalt::nickel {
bool recentOpeningAvailable();
bool canOpenRecentVolume(const QString &identity);
// False only if no action was dispatched. An asynchronous refusal belongs to Nickel.
bool openRecentVolume(const QString &identity, QObject *parent, QPointer<QObject> &action);
} // namespace kobalt::nickel
