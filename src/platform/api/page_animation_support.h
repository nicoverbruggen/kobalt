#pragma once

namespace kobalt {
enum class PageAnimationSupport { Unavailable, Supported, Uncertain, UncertainBothThemes };

inline bool pageAnimationsAvailable(PageAnimationSupport support)
{
    return support != PageAnimationSupport::Unavailable;
}

inline bool pageAnimationsEnabled(PageAnimationSupport support, bool dark)
{
    // PocketBook and older Kobo i.MX displays only attempt the sweep in light mode.
    return pageAnimationsAvailable(support)
            && !(dark && support == PageAnimationSupport::Uncertain);
}
} // namespace kobalt
