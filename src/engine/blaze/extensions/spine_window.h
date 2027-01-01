// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Always include the requested item. Stop at an unknown archive size
// rather than fetching resources to decide which ones to fetch.
template <typename Size>
int koblazeWindowEnd(int first, int count, long long remaining, Size bytes)
{
    int last = first;
    for (int i = first; i < count && i - first < 16 && remaining > 0; ++i) {
        const auto size = bytes(i);
        if (size < 0 || size > remaining)
            break;
        remaining -= size;
        last = i;
    }
    return last;
}
