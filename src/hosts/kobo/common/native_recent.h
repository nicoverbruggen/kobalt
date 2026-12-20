#pragma once
#include "book_menu.h"
#include <QString>
#include <QPointer>
class QObject;

namespace kobalt::nickel {
bool recentOpeningAvailable();
bool canOpenRecentVolume(const QString &identity, RecentReader reader = RecentReader::Kobalt);
// False only if no action was dispatched. An asynchronous refusal belongs to Nickel.
bool openRecentVolume(const QString &identity, QObject *parent, QPointer<QObject> &action,
                      LibraryOpening opening = {});
} // namespace kobalt::nickel
