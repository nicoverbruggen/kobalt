#pragma once
struct ldomNode;
class lString32;

namespace kobalt {
// Classes that can identify headings, notes, initials and other publisher markup.
const lString32 &publisherClasses(ldomNode *node);

// Whether an element holds a note: an explicit note body, a note that page
// notes move to the bottom of the page, or a note container.
bool noteContent(ldomNode *node, unsigned short pageNote);
} // namespace kobalt
