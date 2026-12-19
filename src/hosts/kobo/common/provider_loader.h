#pragma once
#include "provider.h"
#include "publication/book_provider.h"

namespace kobalt::native {
class ProviderLoader
{
public:
    bool add(KobaltBookEntry *entry, KobaltBookMatch *match = nullptr,
             KobaltProviderCacheVersion *version = nullptr,
             KobaltProviderDiskCache *disk = nullptr);
    void load(const QString &configDir);

    const BookProviders &providers() const { return registry; }

private:
    BookProviders registry;
};

const BookProviders &loadBookProviders(const QString &configDir);
} // namespace kobalt::native
