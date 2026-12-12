#pragma once
#include <QString>

namespace kobalt::kosync {
// The position as Kobalt uploads it. Blaze writes /body[1]/DocFragment[N]/body[1]/
// at the start of every EPUB position, and CrossPoint finds the chapter only in the
// form /body/DocFragment[N]/body/. A document has one root body and each
// fragment has one body, so dropping these two [1] does not change the place.
// Remove this once CrossPoint reads both forms.
QString uploadPosition(const QString &position);

// True when two positions name the same place. CREngine reads a step without
// an index as [1], so "p" and "p[1]" are the same element. The server can hold
// the same place without [1] (uploadPosition, older KOReader books) or with it
// (other Kobalt builds, newer KOReader books).
bool samePosition(const QString &a, const QString &b);
} // namespace kobalt::kosync
