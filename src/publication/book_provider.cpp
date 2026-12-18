#include "book_provider.h"
#include "local_resources.h"

namespace kobalt {
namespace {
bool supportsEpub(const BookRequest &request)
{
    if (!request.mediaType.isEmpty())
        return request.mediaType == QLatin1String("application/epub+zip")
                || request.mediaType == QLatin1String("application/x-kobo-epub+zip");
    return request.path.endsWith(QLatin1String(".epub"), Qt::CaseInsensitive)
            || request.path.endsWith(QLatin1String(".epub3"), Qt::CaseInsensitive);
}

std::unique_ptr<native::PublicationEndpoint> openEpub(const BookRequest &request,
                                                      BookInspection *inspection, QString *error)
{
    return native::openLocalPublication(request.path, error, inspection);
}
} // namespace

BookProviders::BookProviders()
{
    add({ "epub", BookAccess::Local, supportsEpub, openEpub });
}

const BookProviders &BookProviders::builtIn()
{
    static const BookProviders registry;
    return registry;
}

bool BookProviders::add(BookProvider provider)
{
    if (provider.id.isEmpty() || !provider.supports || !provider.open)
        return false;
    for (const auto &existing : providers) {
        if (existing.id == provider.id)
            return false;
    }
    providers.push_back(std::move(provider));
    return true;
}

const BookProvider *BookProviders::resolve(const BookRequest &request) const
{
    for (const auto &provider : providers) {
        if (provider.access == request.access && provider.supports(request))
            return &provider;
    }
    return nullptr;
}
} // namespace kobalt
