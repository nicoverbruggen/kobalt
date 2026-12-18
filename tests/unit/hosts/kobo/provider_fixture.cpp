#include "hosts/kobo/common/provider.h"
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef NO_REGISTRATION
namespace {
const KobaltBookHost *host = nullptr;

int available()
{
    return std::getenv("KOBALT_TEST_PROVIDER") != nullptr;
}

int openBook(const KobaltBookRequest *request, KobaltBookSource *book)
{
    if (!request->volume || request->openingContext || std::strcmp(request->identity, "fixture")
        || book->context || book->request)
        return 0;
    std::string title;
    const auto sink = [](void *out, const char *bytes, uint32_t size) {
        static_cast<std::string *>(out)->append(bytes, size);
    };
    if (!host->readMember(request->path, "title", &title, sink) || title != "book")
        return 0;
    book->context = new int(42);
    book->close = [](void *context) { delete static_cast<int *>(context); };
    book->active = [](void *context) { return *static_cast<int *>(context) == 42 ? 1 : 0; };
    book->port = 1234;
    return 1;
}
} // namespace

extern "C" __attribute__((visibility("default"))) KobaltBookMatch kobalt_book_supports_v1;

int kobalt_book_supports_v1(const KobaltBookMetadata *book)
{
    return book && std::strcmp(book->identity, "fixture") == 0
            && std::strcmp(book->mediaType, "application/epub+zip") == 0
            && std::string(book->path).find("/book.epub") != std::string::npos;
}

extern "C" __attribute__((visibility("default"))) KobaltBookEntry kobalt_book_provider_v1;

const KobaltBookProvider *kobalt_book_provider_v1(const KobaltBookHost *api)
{
    if (!api || !api->readMember || !api->reportFailure)
        return nullptr;
    host = api;
    static KobaltBookProvider provider{ "test.reader", host->qtMajor, available, openBook };
    if (const char *mode = std::getenv("KOBALT_TEST_MODE")) {
        if (!std::strcmp(mode, "missing"))
            provider.available = nullptr;
        if (!std::strcmp(mode, "qt"))
            provider.qtMajor++;
        if (!std::strcmp(mode, "id"))
            provider.id = "";
        if (!std::strcmp(mode, "partial"))
            provider.open = nullptr;
        if (!std::strcmp(mode, "reject"))
            return nullptr;
    }
    return &provider;
}
#else
// A different ABI must never be invoked, even to ask its version.
extern "C" __attribute__((visibility("default"))) void kobalt_book_provider_v2()
{
    std::abort();
}
#endif
