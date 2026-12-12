#pragma once
#include <functional>

class QWidget;

namespace kobalt {
enum class ChapterFrame { Opening, Painting, Hiding };

// Optional GUI-thread callbacks. Prepared controls copy these before a reader
// exists. Each chapter panel keeps its own copy for the lifetime of the panel.
struct ReaderPanelEvents
{
    // Synchronous, including when tracing is off. Opening precedes layout,
    // Painting precedes the base paint, and Hiding precedes menu dismissal.
    std::function<void(ChapterFrame)> chapterFrame;
    std::function<void(const char *, int)> trace;
    std::function<bool()> measureChapterRows;
    std::function<void(QWidget *)> watchMenuPaint;

    void mark(const char *stage, int detail = 0) const
    {
        if (trace)
            trace(stage, detail);
    }
};
} // namespace kobalt
