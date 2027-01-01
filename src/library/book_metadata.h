#pragma once
#include "publication/book_provider.h"
#include <QImage>
#include <QIODevice>
#include <QString>

namespace kobalt {
class Publication;
}

namespace kobalt::library {
using BookMetadata = BookPreview;

// The largest stored cover. The shelf view on a 300 ppi screen draws covers
// about this tall, so larger thumbnails would only cost memory.
inline constexpr QSize coverSize{ 240, 360 };
// Raise this when readBookMetadata reads something new. Books read by an
// older version are read again by the next scan.
inline constexpr int metadataVersion = 3;
// Read an existing Library thumbnail with a bounded decode size.
QImage readShelfCover(const QString &path);
// Shared by the shelf, the upload page and the receiver.
const QStringList &localBookExtensions();
int bookExtensionStart(const QString &name);
BookPreview::Result inspectTransferBook(QIODevice &source, const QString &name,
                                        const std::atomic_bool *cancelled = nullptr);
// The cover is scaled to fit maxCover; the shelf size unless a caller needs
// more, as a sleep screen does.
BookMetadata readBookMetadata(QIODevice &source, QSize maxCover = coverSize,
                              BookInspection *failure = nullptr);
BookMetadata readBookMetadata(QIODevice &source, const QString &name, QSize maxCover = coverSize,
                              const std::atomic_bool *cancelled = nullptr,
                              BookInspection *failure = nullptr);
BookMetadata readBookMetadata(QIODevice &source, const Publication &publication,
                              QSize maxCover = coverSize);
} // namespace kobalt::library
