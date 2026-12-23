#pragma once

// The bundled faces that every engine uses for generic families and for
// characters that the reading font lacks.
namespace kobalt {
// Bundled defaults for generic families.
inline constexpr auto publisherSansFontFace = "NV Legible Next";
// Bundled face for the generic monospace family.
inline constexpr auto monospaceFontFace = "IBM Plex Mono";
// Bundled face for MathML and the generic math family.
inline constexpr auto mathFontFace = "Noto Sans Math";
// Bundled face for emoji and the generic emoji family.
inline constexpr auto emojiFontFace = "Noto Emoji";
// Bundled faces, in order, for characters that the reading font lacks.
// Text faces precede Math so its letter glyphs cannot interrupt script shaping.
// Math precedes CJK so shared mathematical symbols keep their math metrics.
// The CJK face has full coverage and localized glyphs selected by HarfBuzz
// from the book or element language. Untagged text uses its Japanese forms.
// Emoji follows CJK, so symbols that another face draws keep their look.
// The engine takes the question mark for unknown characters from the last face.
// The emoji face has none, so a second CJK face from the same file closes the list.
inline constexpr auto fallbackFontFaces =
        "Noto Serif|Noto Naskh Arabic|Noto Serif Hebrew|Noto Serif Armenian|Noto Serif Georgian|Noto Serif Devanagari|Noto Serif Bengali|Noto Serif Tamil|Noto Serif Thai|Noto Sans Math|Noto Serif CJK JP|Noto Emoji|Noto Serif CJK KR";
} // namespace kobalt
