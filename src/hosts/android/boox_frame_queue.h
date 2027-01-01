#pragma once
#include "refresh.h"

namespace kobalt::android {
// This firmware merges all entries with the same mode into one rectangle.
// Give each region its own buffer instead of letting distant strips join.
// On the tested BOOX firmware, even a disjoint GU header and REGAL body in
// one buffer become a whole-screen driver update.
class BooxFrameQueue
{
public:
    void reset()
    {
        ui = {};
        text = {};
        strong = {};
        cleanRequest = 0;
    }

    bool pending() const
    {
        return cleanRequest || !ui.isEmpty() || !text.isEmpty() || !strong.isEmpty();
    }

    QRect nextArea() const
    {
        if (strong.isEmpty() && !text.isEmpty()) {
            return text.boundingRect();
        }
        QRect largest;
        for (const auto &area : strong.isEmpty() ? ui : strong) {
            if (qint64(area.width()) * area.height() > qint64(largest.width()) * largest.height()) {
                largest = area;
            }
        }
        return largest;
    }

    template <class Submit>
    bool prepare(const RefreshFrame &frame, Submit submit)
    {
        // Newer pixels replace the policy of overlapping pending pixels.
        ui = (ui - frame.screenPixels)
                | (frame.screenPixels - frame.textPixels - frame.strongPixels);
        text = (text - frame.screenPixels) | frame.textPixels;
        strong = (strong - frame.screenPixels) | frame.strongPixels;
        if (frame.clean)
            cleanRequest = ++nextRequest;
        return present(submit);
    }

    template <class Submit>
    bool present(Submit submit)
    {
        if (!pending()) {
            return false;
        }
        RefreshFrame frame;
        const bool clean = cleanRequest != 0;
        frame.clean = clean;
        frame.cleanRequest = cleanRequest;
        frame.screenPixels = clean ? ui | text | strong : QRegion(nextArea());
        if (!clean && !strong.isEmpty()) {
            frame.strongPixels = frame.screenPixels;
        } else if (!clean && !text.isEmpty()) {
            frame.text = true;
            frame.textPixels = frame.screenPixels;
        }
        if (!submit(frame)) {
            return false;
        }
        if (clean) {
            reset();
        } else {
            ui -= frame.screenPixels;
            text -= frame.screenPixels;
            strong -= frame.screenPixels;
        }
        return true;
    }

private:
    QRegion ui, text, strong;
    // All canvases submit on the Qt GUI thread and share one Android Surface.
    inline static qint64 nextRequest = 0;
    qint64 cleanRequest = 0;
};
} // namespace kobalt::android
