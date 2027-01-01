#pragma once
#include "book_provider.h"

namespace kobalt {
BookPreview previewFictionBook(QIODevice &file, const QString &name, QSize maxCover,
                               const std::atomic_bool *cancelled = nullptr);
std::unique_ptr<native::PublicationEndpoint> openFictionBook(QIODevice &file,
                                                             const BookRequest &request,
                                                             BookInspection *inspection,
                                                             QByteArray &small);
} // namespace kobalt
