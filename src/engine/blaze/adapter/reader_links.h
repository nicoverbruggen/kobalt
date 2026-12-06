#pragma once
struct ldomNode;

namespace kobalt {
// Whether an element holds a note: an explicit note body, a note that page
// notes move to the bottom of the page, or a note container.
bool noteContent(ldomNode *node);
} // namespace kobalt
