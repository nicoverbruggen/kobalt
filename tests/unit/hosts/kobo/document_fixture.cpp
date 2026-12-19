#include "hosts/kobo/common/provider.h"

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
