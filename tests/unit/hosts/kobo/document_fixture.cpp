#include "hosts/kobo/common/provider.h"

extern "C" __attribute__((
        visibility("default"))) KobaltProviderCacheVersion kobalt_provider_cache_version_v1;

uint32_t kobalt_provider_cache_version_v1()
{
    return 3;
}

extern "C" __attribute__((visibility("default"))) uint32_t kobalt_provider_disk_cache_v1()
{
    return KOBALT_DISK_CACHE_DISABLE;
}

extern "C" __attribute__((visibility("default"))) KobaltDocumentEntry kobalt_document_provider_v1;

const KobaltDocumentProvider *kobalt_document_provider_v1(const KobaltBookHost *host)
{
    static const KobaltDocumentProvider provider{
        "test.document", host->qtMajor, "text/x-kobalt-test", "note",
        [](const char *bytes, uint32_t size, void *receiver, KobaltMemberSink sink) {
            if (*bytes == '!') {
                sink(receiver, bytes, UINT32_MAX);
                sink(receiver, "truncated", 9);
                return 1;
            }
            sink(receiver, "# ", 2);
            sink(receiver, bytes, size);
            return 1;
        }
    };
    return &provider;
}
