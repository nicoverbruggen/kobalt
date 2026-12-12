#include "page_thumbnail_cache.h"
#include <utility>

namespace kobalt::ui {
PageThumbnailCache::Images PageThumbnailCache::overlap(int previous, int target) const
{
    Images retained;
    if (previous >= 0 && qAbs(target - previous) == 1) {
        for (int index = 0; index < 3; ++index) {
            const int oldIndex = target - previous + index;
            if (oldIndex >= 0 && oldIndex < 3)
                retained[index] = images[oldIndex];
        }
    }
    return retained;
}

void PageThumbnailCache::prepare(Images &&retained)
{
    for (int index = 0; index < 3; ++index) {
        images[index] = std::move(retained[index]);
        requested[index] = !images[index].isNull();
    }
}

void PageThumbnailCache::clear()
{
    for (int index = 0; index < 3; ++index) {
        images[index] = {};
        requested[index] = false;
        bookmarks[index] = false;
    }
}

int PageThumbnailCache::nextPage(int center, int totalPages)
{
    for (int index : { 1, 0, 2 }) {
        const int page = center + index - 1;
        if (page < 0 || page >= totalPages || requested[index])
            continue;
        requested[index] = true;
        return page;
    }
    return -1;
}

void PageThumbnailCache::store(int center, int page, QImage image, bool bookmarked)
{
    const int index = page - center + 1;
    if (index >= 0 && index < 3) {
        images[index] = std::move(image);
        bookmarks[index] = bookmarked;
    }
}
} // namespace kobalt::ui
