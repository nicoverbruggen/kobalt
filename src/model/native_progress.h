#pragma once
#include <QJsonObject>
#include <QString>
#include <initializer_list>

namespace kobalt {
struct ReadingProgress
{
    QString book, location;
    qint64 modified = 0;
    int status = 0;
    bool valid = false;

    bool samePosition(const ReadingProgress &other) const
    {
        return valid && other.valid && book == other.book && location == other.location
                && status == other.status;
    }

    bool operator==(const ReadingProgress &other) const
    {
        return samePosition(other) && modified == other.modified;
    }

    QJsonObject json() const
    {
        QJsonObject value;
        value.insert(QStringLiteral("book"), book);
        value.insert(QStringLiteral("location"), location);
        value.insert(QStringLiteral("modified"), QString::number(modified));
        value.insert(QStringLiteral("status"), status);
        value.insert(QStringLiteral("valid"), valid);
        return value;
    }

    static ReadingProgress fromJson(const QJsonObject &value)
    {
        return { value.value("book").toString(), value.value("location").toString(),
                 value.value("modified").toString().toLongLong(), value.value("status").toInt(),
                 value.value("valid").toBool() };
    }
};

// A local checkpoint is authoritative until Nickel has a different, newer
// position than the native baseline stored alongside that checkpoint.
inline bool preferNativeProgress(const ReadingProgress &current, const ReadingProgress &saved)
{
    return current.valid && !current.location.isEmpty() && !current.samePosition(saved)
            && (!saved.valid || current.book != saved.book || current.modified > saved.modified);
}

// Nickel can clear DateLastRead and the location when a book is marked unread.
// Clear progress only for a changed unread status. Keep book settings intact.
inline bool resetNativeUnread(QJsonObject &checkpoint, const ReadingProgress &current)
{
    const auto saved = ReadingProgress::fromJson(checkpoint.value("nickel_progress").toObject());
    if (!current.valid || current.book.isEmpty() || current.status != 0
        || (!checkpoint.isEmpty() && checkpoint.value("book").toString() != current.book)
        || (saved.valid
            && (saved.book != current.book
                || (saved.status == 0 && !preferNativeProgress(current, saved)))))
        return false;
    for (const auto *key : { "position",
                             "note_reference",
                             "imported_native_location",
                             "percent",
                             "stats_main_percent",
                             "stats_volume_percent",
                             "finished_position",
                             "suppress_finish_prompt",
                             "nickel_progress",
                             "native_import_checked",
                             "sync_pending",
                             "native_writeback",
                             "native_writeback_error",
                             "native_writeback_failure",
                             "page",
                             "pages",
                             "next_page",
                             "chapter_page",
                             "chapter_pages",
                             "chapter_title",
                             "book_fraction",
                             "slice_start",
                             "rough_page",
                             "rough_pages",
                             "rough_item_page",
                             "rough_item_pages",
                             "rough_pages_estimated",
                             "rough_item_pages_estimated",
                             "cached_pages",
                             "continues_before",
                             "continues_after",
                             "whole_book_ready" })
        checkpoint.remove(QLatin1String(key));
    checkpoint["book"] = current.book;
    return true;
}
} // namespace kobalt
