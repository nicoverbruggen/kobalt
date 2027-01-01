// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace blaze {
// Prefer static chapters, keeping readable scripted content as a last resort.
// Image resolution only looks at archive metadata.
inline EpubItem *manifestFallback(EpubItem *item, EpubItems &manifest, LVContainerRef archive,
                                  const lString32 &base, bool image)
{
    LVArray<EpubItem *> path;
    EpubItem *result = nullptr;
    while (item) {
        auto &resolution = image ? item->image : item->chapter;
        if (resolution.visited) {
            result = resolution.selected;
            // A cycle can wrap past an unsupported item to a scripted chapter.
            if (!image && !result) {
                for (int i = path.indexOf(item); i >= 0 && i < path.length() && !result; ++i)
                    result = path[i]->chapter.selected;
            }
            break;
        }
        resolution.visited = true;
        path.add(item);
        const auto &type = item->mediaType;
        const bool supported = image
                ? type == "image/jpeg" || type == "image/png" || type == "image/webp"
                        || type == "image/avif" || type == "image/jxl"
                        || type == "image/gif" || type == "image/svg+xml"
                : item->is_xhtml || type == "application/x-dtbook+xml"
                        || type == "image/svg+xml" || type == "text/html";
        if (supported && archive->GetObjectInfo(LVCombineEpubPaths(base, item->href))) {
            if (image || !item->scripted) {
                result = item;
                break;
            }
            resolution.selected = item;
        }
        item = manifest.findById(item->fallback);
    }
    // Each entry needs its own nearest scripted chapter if no static one exists.
    for (int i = path.length() - 1; i >= 0; --i) {
        auto &resolution = image ? path[i]->image : path[i]->chapter;
        if (resolution.selected && (!result || result->scripted))
            result = resolution.selected;
        resolution.selected = result;
    }
    return result;
}

// Only walk the chain again when the metadata-based choice failed to parse.
// Try further static alternatives before scripted ones, and retain the original
// even when its declared media type was wrong. Bound retries on cyclic chains.
inline void chapterRetries(EpubItem *original, EpubItem *preferred, EpubItems &manifest,
                           LVArray<EpubItem *> &candidates)
{
    constexpr int maxFallbacks = 8;
    LVArray<EpubItem *> scripted, seen;
    auto *item = original;
    while (item && seen.length() <= maxFallbacks && seen.indexOf(item) < 0) {
        seen.add(item);
        const bool raster = item->mediaType.startsWith(U"image/") && item->mediaType != "image/svg+xml";
        if (item != preferred && !raster)
            (item->scripted ? scripted : candidates).add(item);
        item = manifest.findById(item->fallback);
    }
    candidates.add(scripted);
}
}
