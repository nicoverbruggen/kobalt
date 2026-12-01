#pragma once
#include <QString>

namespace kobalt::websearch {
struct Provider
{
    const char *id;
    const char *label;
    const char *description;
    const char *queryUrl;
};

inline constexpr auto preference = "web_search_provider";
inline constexpr Provider providers[] = {
    { "duckduckgo", "settings.web_search_duckduckgo", "settings.web_search_duckduckgo_description",
      "https://lite.duckduckgo.com/lite/?q=" },
    { "google", "settings.web_search_google", "settings.web_search_google_description",
      "https://www.google.com/search?q=" },
};

inline int providerIndex(const QString &id)
{
    for (int i = 0; i < int(sizeof(providers) / sizeof(*providers)); ++i)
        if (id == QLatin1String(providers[i].id))
            return i;
    return -1;
}

inline const Provider &provider(const QString &id)
{
    const int index = providerIndex(id);
    return providers[index < 0 ? 0 : index];
}
} // namespace kobalt::websearch
