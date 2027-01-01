# Shared locations

A shared location is a position in the source XHTML of one spine item. It does not depend on the font, the viewport, the pages or the engine. `Location` in [location.h](../../src/publication/location.h) defines it. The [Engine](../../src/engine/engine.h) interface converts between a location and an engine position with `locationOf` and `positionOf`.

Saved data still stores engine positions (CREngine XPointers). No store writes a location yet.

## Format

| Field | Meaning |
| --- | --- |
| `version` | The format version, now 1. A location with another version is not valid. |
| `href` | The spine item, as its path in the publication. |
| `occurrence` | Number of earlier spine items with this href. Defaults to zero. |
| `path` | Element indexes from `<body>`, one for each level. |
| `offset` | Counted code points of the element's text before the position. Negative means the element itself. |
| `after` | Which side of a gap of uncounted characters: the start of the text that follows, or the end of the text before. |

- The path counts element children only. Comments, processing instructions and text do not count. This is the same rule as an EPUB CFI step, without the CFI text syntax.
- The offset is relative to the element at the end of the path, over all text below that element. It is not relative to one text node, because engines split text into nodes in different ways.
- The offset does not count whitespace, soft hyphens or zero-width format characters (`locationUncounted`). An engine can collapse or drop these. CREngine drops a U+FEFF in some places.
- `after` tells apart positions with the same offset. A highlight that ends after a word and one that starts at the next word have the same offset and a different `after`.
- An empty path with a negative offset is the start of the spine item.
- A page number or a percent is never a location.

## Why this format

- CREngine's XPointer is a path in the XHTML of one spine item, with a text step and an offset. The shared location has the same shape, so the conversion is direct.
- The XPointer itself is not portable. It counts siblings by name, skips CREngine's boxing nodes and changes with `dom_version`. A path in the source file depends on none of these.
- EPUB CFI describes the same structure. Its text form adds parsing work and its spine step uses the package document. A location can be written as a CFI later if export needs it.

## Conversion in Blaze

[reader_locations.h](../../src/engine/blaze/adapter/reader_locations.h) maps a location to CREngine's DOM. A spine item is a `DocFragment` with one `<body>`.

- CREngine wrapper elements (`autoBoxing`, `tabularBox`, `rubyBox`, `mathBox`, `floatBox`, `inlineBox`) are not in the source, so a path passes through them.
- Generated content (`pseudoElem`) is ignored. A position inside generated content has no location.
- An XPointer to an element with a child offset becomes the location of the element.
- `locationOf` reports a location that is not exact, for example for a position inside whitespace, as the nearest one in the source.

`positionOf` reports one of these results:

| Result | Meaning |
| --- | --- |
| Exact | The path and the offset resolved. |
| Approximate | The element resolved, the offset did not. |
| Unresolved | Nothing resolved. The caller keeps the location unchanged. |

## Round-trip results

`engine.location-round-trip` checks the conversion on the EPUB fixtures. See [Layout checks](../validation/layout.md). The same executable takes a folder of EPUB files and reports on each. On a local set of Standard Ebooks editions (novels, verse, drama, books with many notes and tables):

- Every sampled position returned to the same place in the text. Most returned the identical XPointer string. The rest returned another XPointer at the same place, with only whitespace or markup between the two.
- Every sampled element had the same path and name in the source XHTML.
- The counted text was the same in the source and in CREngine for every sampled element, once zero-width characters were left out of the count.

All tested books are clean XHTML. Books with malformed markup, with named entities that need a DTD, or from other tool chains were not tested. For such a book the conversion can fail or give another place, and the test does not show how often.
