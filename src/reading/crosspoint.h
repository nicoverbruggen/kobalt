#pragma once
#include "storage/highlight_store.h"
#include "storage/bookmark_store.h"
#include <QJsonArray>
#include <functional>
class QObject;

namespace kobalt {
class HighlightSession;
class BookmarkSession;
class ReaderSession;

namespace kosync {
class Client;
}

namespace crosspoint {
struct ClippingPlan
{
    QVector<Highlight> local, incoming;
    QVector<Bookmark> bookmarks;
    QJsonArray uploads, patches, bookmarkUploads;
    QJsonObject state;
    int skipped = 0;
    bool changed = false;
};

ClippingPlan planClippings(const QString &, const QByteArray &, QVector<Highlight>,
                           const QJsonArray &, QJsonObject state = {});
void planBookmarks(ClippingPlan &, QVector<Bookmark>, const QJsonArray &,
                   const QHash<QString, double> &);
void synchronize(QObject *, kosync::Client &, ReaderSession &, HighlightSession &,
                 BookmarkSession &, std::function<void(QString)>);
} // namespace crosspoint
} // namespace kobalt
