#include "provider_loader.h"

namespace kobalt::native {
const BookProviders &loadBookProviders(const QString &configDir)
{
    static ProviderLoader loader;
    loader.load(configDir);
    return loader.providers();
}
} // namespace kobalt::native
