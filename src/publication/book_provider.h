#pragma once
#include "publication_endpoint.h"
#include <deque>
#include <functional>

namespace kobalt {
struct BookInspection;

// Access is decided by the host. A native request must never fall through to
// an ordinary file reader. A supplied media type takes precedence over a suffix.
enum class BookAccess { Local, Native };

struct BookRequest
{
    QString path;
    QString identity{};
    QString mediaType{};
    BookAccess access = BookAccess::Local;
    const void *volume = nullptr;
    const void *openingContext = nullptr;
};

struct BookProvider
{
    QByteArray id;
    BookAccess access;
    // Match metadata only. Opening is the first point that may read the book.
    std::function<bool(const BookRequest &)> supports;
    std::function<std::unique_ptr<native::PublicationEndpoint>(const BookRequest &,
                                                               BookInspection *, QString *)>
            open;
};

// Register before use. The first matching provider owns the opening. A null
// result from resolve means unsupported. A null endpoint is an opening failure.
class BookProviders
{
public:
    BookProviders();
    bool add(BookProvider provider);

    int count() const { return int(providers.size()); }

    const BookProvider *resolve(const BookRequest &request) const;
    static const BookProviders &builtIn();

private:
    // Selections remain valid for the lifetime of the registry.
    std::deque<BookProvider> providers;
};
} // namespace kobalt
