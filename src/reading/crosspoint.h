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
enum class AnnotationResult;
}

namespace crosspoint {
// The message may report skipped rows even when the exchange committed.
using Done = std::function<void(QString, kosync::AnnotationResult)>;
struct ClippingPlan
{
    QVector<Highlight> local, incoming;
    QVector<Bookmark> bookmarks;
    QJsonArray uploads, patches, bookmarkUploads;
    QJsonObject state, pending;
    int skipped = 0;
    bool changed = false;
};

ClippingPlan planClippings(const QString &, const QByteArray &, QVector<Highlight>,
                           const QJsonArray &, QJsonObject state = {});
void planBookmarks(ClippingPlan &, QVector<Bookmark>, const QJsonArray &,
                   const QHash<QString, double> &);
void synchronize(QObject *, kosync::Client &, ReaderSession &, HighlightSession &,
                 BookmarkSession &, Done);
} // namespace crosspoint
} // namespace kobalt
