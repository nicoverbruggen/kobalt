#pragma once
#include <QImage>
#include <array>

namespace kobalt::ui {
// Keep the three masters at the middle card's resolution so a side page
// can move to the middle without enlarging its fitted image.
class PageThumbnailCache
{
public:
    using Images = std::array<QImage, 3>;
    Images overlap(int previous, int target) const;
    void prepare(Images &&retained);
    void clear();

    // The caller can have one request in flight. A null reply still counts
    // as an attempt, so a failed page cannot stall the rest of the strip.
    int nextPage(int center, int totalPages);
    void store(int center, int page, QImage image, bool bookmarked);

    const QImage &image(int index) const { return images[index]; }

    bool bookmarked(int index) const { return bookmarks[index]; }

private:
    Images images;
    bool requested[3] = {};
    bool bookmarks[3] = {};
};
} // namespace kobalt::ui
