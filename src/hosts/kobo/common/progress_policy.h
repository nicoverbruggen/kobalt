#pragma once
#include "native_location.h"
#include "reading/reading_progress.h"
#include "reading/native_sync_policy.h"
#include <QRegularExpression>
#include <QUrl>

namespace kobalt::nickel {
// Nickel may remove a saved KEPUB character offset without changing its date.
// The reverse transition is a new position and still needs a choice.
inline bool acceptsPositionNormalization(const ReadingProgress &saved,
                                         const ReadingProgress &incoming)
{
    if (!saved.valid || !incoming.valid || saved.book != incoming.book
        || saved.status != incoming.status || saved.modified != incoming.modified)
        return false;
    static const QRegularExpression position(
            QStringLiteral("\\A([^#]+#kobo\\.[0-9]+\\.[0-9]+):([0-9]+)\\z"));
    const auto match = position.match(saved.location);
    bool validOffset = false;
    const int offset = match.captured(2).toInt(&validOffset);
    if (!match.hasMatch() || !validOffset || offset <= 0)
        return false;
    const auto span = match.captured(1);
    return incoming.location == span || incoming.location == span + QLatin1String(":0");
}

// Older builds could checkpoint a fallback page with the CFI as its baseline
// before writing to Nickel. Try that same CFI once even when its date matches.
inline bool retryLegacyCfi(const ReadingProgress &current, const ReadingProgress &saved,
                           const QJsonObject &checkpoint)
{
    const int start = nativeCfiStart(current.location);
    if (start < 0 || !current.valid || !saved.valid || current.book != saved.book
        || current.modified != saved.modified || current.status != saved.status
        || checkpoint.value("native_import_checked").toBool())
        return false;
    const auto cfi = current.location.mid(start);
    const auto imported = checkpoint.value("imported_native_location").toString();
    if (imported == current.location || imported == cfi)
        return false;
    if (saved.location == current.location || saved.location == cfi)
        return true;
    // For a bare CFI or the reported chapter-and-CFI form, old Qt5 escaped the whole bookmark.
    const auto raw = QUrl::fromPercentEncoding(current.location.left(start).toUtf8()) + cfi;
    return saved.location == QString::fromLatin1(QUrl::toPercentEncoding(raw, "/"));
}

// Every supported native book can record activity when its position cannot
// be mapped. The adapter preserves the bookmark and sync flag and sends no
// bookmark upload for an activity-only save.
inline bool allowsUnmappedPosition(const QString &identity)
{
    return !identity.isEmpty();
}

inline NativeSyncPolicy nativeSyncPolicy(const QString &identity, bool koboCloud = false)
{
    return { koboCloud || !identity.startsWith("file:///"),
             koboCloud ? QStringLiteral("kosync.kobo_cloud")
                       : QStringLiteral("kosync.native_sync") };
}
} // namespace kobalt::nickel
