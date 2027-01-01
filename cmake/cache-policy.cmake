# Parsed-book compatibility is explicit, not a fingerprint of build inputs.
# Retain the beta 7 policy token so compatible updates can reuse its caches.
# Change only the affected parser's format in document_cache.h.
set(layout_policy "849b421de582bf6b89f84263eab8e27dabd97cc0a8cfc807504f170a6ac35b2a")

# Increment for layout/metrics changes not covered by CREngine's formatting
# version. Figure keep-together defaults require repagination, not reparsing.
# Version 5: repaginate caches that may contain another book's publisher-font metrics.
# Version 6: repaginate page notes with percent-encoded fragment links.
# Version 7: select normal shaping for small documents and chapter slices.
# Version 8: restore the paragraph's float geometry when painting saved layouts.
# Version 9: repaginate books shaped with overlapping Latin glyph-cache slots or stale font axes.
# Version 10: repaginate chapter slices with corrected breaks after tables.
# Version 11: repaginate text using the selected font's small caps.
# Version 12: repaginate small caps for scripts without native substitutions.
# Version 13: record forced page endings for chapter alignment in two-column layouts.
# Version 14: size single flex items to their content.
# Version 15: column alignment and inline flex sizing.
# Version 16: correct constrained flex rows and intrinsic inline flex sizing.
# Version 17: rebuild layouts that resumed with another publication’s language.
# Version 18: repaginate flex rows with horizontal item margins.
# Version 19: repaginate block flex rows with percentage item width limits.
# Version 20: repaginate flex rows with horizontal auto margins.
# Version 21: repaginate emergency Thai line wraps around attached vowels and marks.
# Version 22: native small caps for all-small-caps without c2sc, and Croatian hyphen line breaks.
# Version 23: repaginate tall inline boxes and table rows at line boundaries.
# Version 24: repaginate with regular weights for light text in substitute fonts and for light weight normalization.
# Version 25: repaginate with the updated NV Garamond metrics.
# Version 26: repaginate after the engine fixes for writing mode across page breaks, shaping state
# and stale metrics in font fallback, the style of the final element at a node-part boundary,
# footnotes in expanded full-page tables and the legacy HTML font size clamp.
# Version 27: repaginate oversized keep-together groups with widow and orphan protection.
# Version 28: keep full-size metrics for uncased letters in synthetic small caps.
# Version 29: repaginate chapter slices whose start or end differed from the whole book: after an empty
# block or a tall heading, at the end of a table row, or in a block kept with the next.
# Version 30: a line taller than the page loses leading to fit, a space after an emergency line
# break stays on the line before, and pages of only a margin or padding can be left out.
# Version 31: chapter slices can end at a paragraph whose source starts with white space.
# Version 32: preserve the part of a chapter-start margin occupied by a float.
# Version 33: break table rows taller than a page between lines when page notes are off.
# Version 34: add the wrapper margin rule to book normalization.
# Version 35: keep footnotes deferred past the last line of the book.
# Version 36: keep the writing mode on pages of continued footnotes.
# Version 37: rebuild page spacing maps for centered paragraphs and chapter spacers.
# Version 38: keep non-linear sections with nested footnote asides in one flow and adjacent non-linear spine items separate.
# Version 39: include lists and block quotes in Gutenberg page notes.
# Version 40: rebuild page spacing maps for floated opening letters in spans.
# Version 41: repaginate drop caps with the selected reading font.
# Version 42: repaginate tall table rows with staggered lines.
# Version 43: repaginate vertical text with centered punctuation, Chinese exclamation or question marks, or fonts without vertical metrics.
# Version 44: repaginate vertical text with upright symbols, letters or private characters, combining marks, tate-chu-yoko,
# emphasis marks, ruby, superscript, list markers, or Latin text next to punctuation. Repaginate books that mix
# vertical and horizontal chapters, text with Bopomofo tones or Hangul letters, and horizontal text with variation selectors.
# Repaginate vertical text with the default margins of paragraphs, headings, quotes or lists. Balance full vertical pages.
# Version 45: repaginate text with emoji.
# Version 46: repaginate blocks, tables, table cells, floats and inline blocks that cross the writing mode around them,
# and vertical text with images, tables, floats or initial-letter.
# Version 47: repaginate blocks with a page note or a page break that cross the writing mode around them, tall table rows
# with such blocks, and slices of chapters without a writing mode.
# Version 48: repaginate vertical text with inline blocks or floats, and tall table rows with centered cells
# or with blocks that cross the writing mode.
# Version 49: repaginate forced page breaks above negative margins, and slices after blocks taller than their text.
# Version 50: repaginate multi-page inline boxes, lines that fit only a repeated hyphen
# and MathML operators without italic correction. The parsed book remains valid.
# Version 51: repaginate boxes without text, such as a plate, below a forced page break.
# Version 52: repaginate justified prose with paragraph-wide line breaks.
# Version 53: rebuild page starts when a tighter justified line removes a final line.
# Version 54: refresh page starts after scaling and guarding justified breaks.
# Version 55: repaginate justified paragraphs scored with a spacing transition penalty.
# Version 56: rebuild page starts after accounting for tightened endings and lines without gaps.
# Version 57: repaginate with Classic by default and the revised Smart paragraph search.
# Version 58: repaginate language-sensitive text, manual hyphens, full-width
# transforms and publisher word breaks. The EPUB parser also changed.
# Version 59: repaginate text that used wider synthetic strokes below bold in
# bundled CJK fallback. The primary font and its style hash can stay the same.
# Version 60: logical sides, vertical glyph advances and note axes affect
# line breaks and pagination across parsers. Keep the parsed documents.
# Version 61: missing Cyrillic letters now use Sourcerer before Noto Serif.
# The primary font and parsed text can stay identical while line widths change.
# Version 62: inherited odd-pixel indents change intrinsic table and float widths.
# FictionBook and Markdown tables can reflow even when the parsed text is unchanged.
# Version 63: external SVGs with XML prefixes can replace a 50 by 50 placeholder.
# Cached page geometry does not identify which images used the fallback size.
# Version 64: rebuild layouts for nth selectors, table geometry and language-specific hyphenation.
set(rendering_version 64)
file(GLOB cache_patterns CONFIGURE_DEPENDS
    "${KOBALT_ROOT}/assets/hyph/*.pattern" "${KOBALT_ROOT}/assets/hyph/*.khg")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${cache_patterns})
set(cache_hashes "${rendering_version};")
foreach(input IN LISTS cache_patterns)
    file(SHA256 "${input}" digest)
    file(RELATIVE_PATH name "${KOBALT_ROOT}" "${input}")
    string(APPEND cache_hashes "${name}:${digest};")
endforeach()
string(SHA256 rendering_policy "${cache_hashes}")
