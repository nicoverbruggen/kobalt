#pragma once

#include "app/reader/window/reader_p.h"
#include "reading/bookmark_session.h"
#include "reading/highlight_session.h"

// Lets lifecycle tests reach parts of the reader that no control exposes.
namespace kobalt::reader {
struct ReaderTestAccess
{
    explicit ReaderTestAccess(ReaderWindow *window) : reader(*static_cast<Reader *>(window)) { }

    Reader &reader;

    void hideMenu() { reader.topControls->hide(); }

    void hideSync(bool hidden)
    {
        reader.preferences[features::keys[features::Kosync]] = hidden;
        sync().applyFeaturePreference();
    }

    HighlightSession *marks() const { return reader.highlights.get(); }

    BookmarkSession *pins() const { return reader.bookmarks.get(); }

    KosyncController &sync() const { return *reader.progressSync; }

    // Refreshes the page as if idle layout had changed its number in the chapter.
    void renumberPage()
    {
        reader.annotation->draft.setViewport("another number");
        reader.refresh();
    }
};
} // namespace kobalt::reader
