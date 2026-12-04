#pragma once

// The host and the QPA plugin share these properties on the same QWindow.
// Each opening gets a new ticket so a queued redraw from an earlier tap
// cannot release the current opening's hold.
namespace kobalt::pocketbook::handoff {
inline constexpr char requested[] = "kobalt.requestedChapterFrame";
inline constexpr char painted[] = "kobalt.paintedChapterFrame";
inline constexpr char flushed[] = "kobalt.flushedChapterFrame";
} // namespace kobalt::pocketbook::handoff
