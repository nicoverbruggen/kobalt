#pragma once
#include "annotation_sync_policy.h"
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
} // namespace kosync

namespace crosspoint {
inline constexpr int maxItemIdLength = 64;
inline constexpr AnnotationSyncPolicy policy{ true, true, 4096, 128 };
bool supportsBook(const QString &identity);
QString wireId(const QString &id);

// A choice applies only to the scoped pair the reader compared.
struct Review
{
    enum Choice { Undecided, Local, Server };

    QString scope, key, local, remote, anchor;
    QJsonValue revision;
    QString excerpt;
    Choice choice = Undecided;
};

struct ClippingPlan
{
    QVector<Highlight> local, incoming;
    QVector<Bookmark> bookmarks;
    QJsonArray uploads, patches, bookmarkUploads;
    QJsonObject state, pending;
    int skipped = 0;
    int conflicts = 0;
    QVector<Review> reviews;
    bool changed = false;
};

ClippingPlan planClippings(const QString &, const QByteArray &, QVector<Highlight>,
                           const QJsonArray &, QJsonObject state = {}, const Review &decision = {},
                           const QString &editedNote = {});
void planBookmarks(ClippingPlan &, QVector<Bookmark>, const QJsonArray &,
                   const QHash<QString, double> &, const Review &decision = {},
                   const QString &editedPin = {});
using Done = std::function<void(QString, kosync::AnnotationResult, QVector<Review>)>;
void synchronize(QObject *, kosync::Client &, ReaderSession &, HighlightSession &,
                 BookmarkSession &, Done, Review decision = {});
} // namespace crosspoint
} // namespace kobalt
