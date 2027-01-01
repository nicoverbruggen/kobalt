# Blaze changes for CREngine maintainers

Hi there, KOReader/CREngine maintainers. Thank you so much for making an awesome engine.

This is Blaze. It is a hard fork of KOReader's CREngine. This file lists what Blaze changed in the code it inherited, so that CREngine maintainers can decide what, if anything, they want to take. Please take what you find useful.

Blaze started from `koreader/crengine` commit `4ce1aed17e9d7852e047e0b9b0bf6a637486fd97`. A `Blaze:` comment marks most changes in inherited files.

- **Upstream baseline.** Blaze incorporates CREngine changes through [`a459d926`](https://github.com/koreader/crengine/commit/a459d926862ca92ce4701d2c1ecfb7244d2a2a68) (2026-11-21). We checked the Blaze patches against this revision. Each **Upstream** assessment refers to this baseline.
- **Last check.** We compared Blaze at `ee6d10be` with the [December 29, 2026 commit `1243d335`](https://github.com/koreader/crengine/commit/1243d3359bcacb99f8ed1d57e86b67a1d3ff98c3) on `koreader/crengine` master. The **Last check** notes describe where [the 34 commits since the baseline](https://github.com/koreader/crengine/compare/a459d926862ca92ce4701d2c1ecfb7244d2a2a68...1243d3359bcacb99f8ed1d57e86b67a1d3ff98c3) overlap with Blaze. This source review did not change Blaze.

Each entry says how we know about the problem. "Reproduced" means that we took the Blaze change out again, ran a small input through Blaze with AddressSanitizer, and saw the failure go away with the change. "Reproduced in stock KOReader" means that a control EPUB failed in KOReader v2026.07.1. Otherwise we found the problem by reading the code.

Each entry starts with a short summary and then gives the details. **Code:** names the Blaze source to read. **Upstream:** gives the state of upstream at `a459d926`:

- "Present upstream" means that upstream still has the behavior that Blaze changed.
- "Partly upstream" means that upstream has part of the change.
- "Not upstream" means that upstream has no such feature or interface.

Speed figures are single trials of one operation on one device, a Kobo Clara BW, unless the entry names another machine. They do not add up to a gain for a whole book.

Block quotes are notes from Kobalt's author.

The sections come in this order. In each section, the entries that we expect to be most useful to CREngine maintainers come first.

- [Speedups](#speedups): less work or less memory for the same result.
- [Features](#features): CSS and EPUB support that upstream does not have.
- [Bug fixes](#bug-fixes): crashes, leaks, undefined behavior and wrong output that KOReader users can meet.
- [Hardening](#hardening): defects that need damaged or crafted input, or that we could not reach in KOReader.
- [How Blaze opens a book in parts](#how-blaze-opens-a-book-in-parts): how Blaze loads part of a book, lays out part of a chapter, stops work and builds the whole book in the background.
- [Changes for Kobalt's reader](#changes-for-kobalts-reader): host interfaces that Kobalt needs. They are listed for completeness and are unlikely to fit upstream.

## Speedups

### Large JPEG images decode at a smaller size

**Summary:** a JPEG that is drawn smaller than its size is decoded at a reduced scale, and its rows are scaled as they arrive.

Upstream decodes the full image and then scales it down. When the drawing target accepts a smaller raster, Blaze asks libjpeg for 1/2, 1/4 or 1/8 of the size, whichever is still at least the target size, and scales each row as it arrives with the filters and rounding of `qSmoothScaleImage`. It does this only when the image size is a multiple of the MCU size, so that padding cannot bleed into the last row or column. This needs two new decoder callback methods, `GetRasterTargetSize` and `OnStartRasterDecode`. We took the idea from web engines such as Firefox, which decodes images at the size they are drawn ([Downscaler.h](https://searchfox.org/mozilla-central/source/image/Downscaler.h)).

It helps only images that are drawn at half their size or less. Covers and photos in EPUBs are often that large. Decoding and scaling such a JPEG took roughly a quarter of the CPU time. The output is not the same pixel for pixel, so check the quality on real images.

On ARM with NEON, the row scaler keeps three rows of horizontal sums when it shrinks both dimensions and the output height exceeds half the input height. Adjacent output rows can share a source row. Filtering that row once saves work on large covers. The horizontal and vertical steps round at the same points as the full image filter.

**Code:** [lvimg.h](crengine/include/lvimg.h), `LVJpegImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp), the decoder callback in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp), and `SmoothRowScaler` in [qimagescale.cpp](crengine/qimagescale/qimagescale.cpp).

**Upstream:** present upstream.

### Cached pages survive a restart with temporary font copies

**Summary:** the font-list hash can use a stable filename for a font that the host extracts on each start.

Kobo supplies some system fonts in compressed files. Kobalt decompresses them into a private temporary directory. Each filename beneath that directory contains the SHA-256 of the decoded font and its logical name. Upstream includes the complete path in the font-list hash. After Nickel restarts, the temporary directory has a new name, so CREngine discards the cached page layout even when every font and rendering setting is the same.

Blaze lets the host identify its content-addressed font directory before registering fonts. A face from that directory keeps its relative filename for the font-list hash. FreeType still opens the full path. Replacing the decoded bytes changes the relative filename and invalidates cached pages. Other font files keep their existing keys.

**Code:** `SetContentAddressedFontDirectory` and `GetFontListHash` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream. We checked the path hash in the pinned revision and reproduced the unnecessary pagination with Kobo firmware.

### PNG images decode one row at a time

**Summary:** a PNG that is not interlaced needs one row of memory, not the whole image.

Upstream reads all rows into one buffer and then hands them to the drawing callback, which uses each row before the next one. Blaze reads and hands over one row at a time. An interlaced PNG still needs all rows, and Blaze limits that buffer to 64 MB, because inline data images skip the resource size check.

In a desktop test, the peak memory fell from 61 to 30 MiB, and the output was the same pixel for pixel. Decoding and scaling took about a sixth less CPU on a Clara BW, but almost no less in a Kobo emulator. The memory is the main gain.

Two behaviors change. Without smooth scaling, a PNG that fails halfway has already drawn its first rows. With smooth scaling, rows are buffered, and `OnEndDecode` with an error now skips the draw, where upstream drew the partial image.

**Code:** `LVPngImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### WebP images read only their header for the size, and decode at a smaller size

**Summary:** the size of a WebP image comes from its first 64 bytes, and a still image that is drawn smaller than its size is decoded at that size.

Upstream learns the size of a WebP image by calling `Decode(NULL)`, which reads the whole compressed file into memory before `WebPGetInfo` reads the header. Blaze reads the first 64 bytes and calls `WebPGetFeatures`. Layout needs the size of every image, so a book with many WebP images no longer reads each file to lay out a page.

Upstream decodes every WebP image through `WebPAnimDecoder`, which makes a full-size canvas, also for a still image. Blaze decodes a still image with `WebPDecode`. When the drawing target accepts a smaller raster (`GetRasterTargetSize`, see [Large JPEG images decode at a smaller size](#large-jpeg-images-decode-at-a-smaller-size)), libwebp scales while it decodes, so the full-size image is never made. Upstream also shows only the first frame of an animated image. Blaze gets that frame from `WebPDemux` and decodes it into one canvas at its offset, where the animation decoder keeps two full canvases.

Blaze also refuses a WebP file larger than 32 MB or an image of more than 16 million pixels. Upstream has no limits for WebP, and it calls `WebPAnimDecoderGetInfo` without checking that `WebPAnimDecoderNew` returned a decoder. We found these by reading the code.

We did not measure this change on its own. The output of a scaled still image is not the same pixel for pixel, so check the quality on real images.

**Code:** `LVWebpImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp) and `decodeWebp` in [webp_decode.h](extensions/webp_decode.h).

**Upstream:** present upstream.

### SVG images with plain sizes read only their root element for the size

**Summary:** when the root `<svg>` element gives `width` and `height` as plain numbers or px values, the size comes from the first 1 KB of the file, and LunaSVG does not build the document.

Upstream learns the size of an SVG image by calling `Decode(NULL)`, which builds the whole LunaSVG document and lays it out. Layout needs the size of every image, so a book with many SVG images builds each document once before its first page. Blaze reads the first 1,024 and the last 16 bytes of the file. It skips the XML declaration, comments and a document type, reads the attributes of the root element, and uses its `width` and `height` when both are plain numbers or px values and the file ends with `</svg>`. Any other unit, a percentage, zero, a missing attribute, a root that sets its display, a prefixed root element or a document type with an internal subset uses LunaSVG as before. The document is built when the image is drawn.

For the 2,273 MathJax SVG images of Project Gutenberg's *Calculus Made Easy*, every size is the same as LunaSVG's, and the pages are the same pixel for pixel. A fresh opening of that book, which lays out the whole book, took 211 ms before and 122 ms after (medians of five interleaved pairs on a Mac).

LunaSVG can still refuse a file for a reason after its root element: damaged XML, a style sheet that hides the root, or the element nesting limit that Kobalt's LunaSVG build adds (`dependencies/patches/lunasvg-resource-limits.patch`). If such a file has plain root sizes and ends with `</svg>`, it now gets an image source with those sizes and draws nothing. Upstream gets no image source for it and lays out its 16 by 16 placeholder image instead.

**Code:** `LVSvgImageSource::ReadHeaderSize` in [lvimg.cpp](crengine/src/lvimg.cpp) and `svgHeaderSize` in [svg_size.h](extensions/svg_size.h).

**Upstream:** present upstream.

### Opaque SVG pixels keep their RGB values

**Summary:** Blaze skips three divisions per opaque pixel when it converts the LunaSVG bitmap.

LunaSVG supplies premultiplied RGB. Upstream converts each nonzero alpha pixel to straight RGB by multiplying each channel by 255 and dividing by alpha. At alpha 255 the channels already have the required values. Blaze only inverts the alpha byte for these pixels. Partially transparent pixels still need the division.

On a Kobo Clara BW, painting the first page of Project Gutenberg's *Alice's Adventures in Wonderland* took 342 ms before and 175 ms after the change. The cover is a JPEG inside an inline SVG. These are medians of seven renders per build at 1072 × 1448. The rendered pixels matched in every run.

**Code:** `LVSvgImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### Packed hyphenation patterns

**Summary:** hyphenation patterns can load from a compact binary file, with the XML patterns as a fallback.

Loading the German XML patterns is slow on an e-reader. `HyphMan::compilePatterns` turns a pattern file into a packed file ahead of time, and the loader then reads it without parsing XML. Loading German took about 95% less CPU on a Clara BW. Eight more dictionaries took 70 to 93% less in a Kobo emulator, with the same breaks. The format holds patterns whose letters fit in Latin-1, so it is for Latin-script languages. The packed file records the checksum of its source, and a missing, damaged or old packed file falls back to the XML.

In Kobalt the host supplies the packed files. Upstream could build them with its pattern files instead.

**Code:** [packed_hyphenation.inc](extensions/packed_hyphenation.inc) and [hyphman.cpp](crengine/src/hyphman.cpp).

**Upstream:** not upstream.

### Selector matching skips rules that cannot match

**Summary:** the style pass tests fewer selectors per node, with the same cascade order.

Upstream already checks the class of the first rule with `quickClassCheck`, but it still walks every selector. Blaze adds two filters. Active stylesheets index universal selectors whose first rule requires a class or ID. The matcher looks up the node's classes and ID, including the original ID before EPUB import added a chapter prefix. It also visits all unindexed selectors. Class and ID hashes share buckets. The full selector check resolves collisions. Pseudo-element rules stay out of the index because they can test the originating element.

Each selector also records the element names and classes that its ancestors must have. A quick ancestor check rejects it before the full match. The merge keeps the cascade order. A tie still goes to the element chain.

Both filters are the same idea as in browser engines. Blink's [RuleSet](https://github.com/chromium/chromium/blob/main/third_party/blink/renderer/core/css/rule_set.h) groups rules by id, class and tag, and WebKit's [SelectorFilter](https://github.com/WebKit/WebKit/blob/main/Source/WebCore/css/SelectorFilter.h) rejects descendant selectors with a Bloom filter of ancestor names and classes.

The gain depends on the stylesheet. On a fixture with many class rules, opening took about a seventh less CPU. Ordinary books gain little.

**Code:** [css_ancestors.cpp](extensions/css_ancestors.cpp), [css_class_index.cpp](extensions/css_class_index.cpp), and `quickAncestorCheck` and the merge in [lvstsheet.cpp](crengine/src/lvstsheet.cpp). The index updates in `detachScope` follow Blaze's stylesheet scopes, described in the next entry.

**Upstream:** present upstream.

### Carry the visibility of ancestors during layout

**Summary:** When Blaze sets the rendering methods after computing styles, it passes down whether a non-root ancestor has `display: none`.

Each parent reads its own display value when it first visits an element child. Children still finish before the parent. During parsing, the tree can change, so the parser still checks the live ancestors.

**Code:** `initNodeRendMethod` and `updateRendMethod` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream. During layout, `initNodeRendMethod` calls `hasInvisibleParent`, which walks from the node towards the root looking for `display: none`.

### Reuse a plain paragraph or span style

**Summary:** adjacent text paragraphs or spans can share a computed style within one parent when their tags and attributes match.

KePub often wraps each sentence in a span with a different ID. Spans can differ in ID value if neither stylesheet checked an ID selector or attribute nor used an index with ID selectors. The parser checks the previous sibling again after closing it. It also accepts paragraphs that contain only text and text-only spans if the saved style is unchanged. During layout, Blaze visits the children of a paragraph even when it reuses the parent style. It checks for selector dependencies again after leaving the subtree. The layout pass keeps its own candidate while visiting children. Each pass resolves the font for the current fragment. A sibling selector, pseudo-class, text condition, pseudo-element or node-dependent declaration prevents reuse, even if its condition fails. Inline styles take the ordinary path. The reader still recomputes styles after it marks the body text.

**Code:** `onBodyEnter` and `updateStyleDataRecursive` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), with the selector checks in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** present upstream. Both `onBodyEnter` and `updateStyleDataRecursive` call `initNodeStyle` for each ordinary paragraph or span, even when it matches the previous sibling.

### Stylesheet scopes copy selectors only when needed

**Summary:** entering and leaving a DocFragment stylesheet no longer copies every selector twice.

Upstream `LVStyleSheet::push()` copies every selector chain with `dup()`, and `pop()` copies them all again with `set()`. The style pass does this for each DocFragment, so a book with hundreds of fragments and a large stylesheet pays it hundreds of times. Blaze's `push()` only records the selector count. The first `parseAndAdvance` or `merge` after a push copies the chains and keeps the original, and `pop()` swaps the original back without a copy.

**Code:** `SavedScope`, `push` and `pop` in [lvstsheet.h](crengine/include/lvstsheet.h), and `detachScope` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp). `ScopedPush` belongs to Blaze's cancellation support and is not needed upstream.

**Upstream:** present upstream. We did not measure this change on its own.

### Sibling walks find the next child fast

**Summary:** a walk over the children of a large parent is linear, not quadratic.

Before scanning from the start, Blaze checks the last child index for the same parent and its immediate neighbors. In lists of at least 64 children, it checks two slots on either side. This covers chapter targets separated by a rule or an unlinked paragraph. Long lists have a separate hint so that a lookup in a short list of ancestors does not displace it.

While building the table of contents, Blaze remembers the last direct child and the count of earlier matches for two parent and tag pairs. This lets normalized XPointers resume counting even when targets alternate between headings and paragraphs. A backward jump or a missing pair starts from the beginning. The scan still descends into boxing nodes. The cursor lasts for one pass over the unchanged document.

**Code:** `findChildIndex`, `LVTocItem::getPath` and `ldomXPointer::toStringV2` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Glyph bitmap lookup

**Summary:** a font finds a cached bitmap by searching one of 32 buckets. The global cache still evicts glyphs by recency and holds 256 KiB of bitmap entries.

The default upstream configuration searches one linked list per local cache. Blaze reuses the list links in each glyph for its bucket. This costs 30 extra pointers per local cache. In a desktop layout and paint probe with Trevelyan’s Type Tester, the same 8,732 lookups inspected 9,744 entries instead of 169,026 with the original eviction order. Blaze also moves a hit on the oldest glyph to the front. The upstream refresh checks the tail where it should check the head. We found that by reading the pinned source.

**Code:** `LVFontLocalGlyphCache` in [lvfntman.h](crengine/include/lvfntman.h) and [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream.

### Blend opaque black glyphs with the background

**Summary:** the 32-bit draw buffer scales the background channels directly when the glyph ink is opaque black.

In the original blend, the ink contributes zero to each color channel. For any nonzero bitmap coverage, the remaining background weight is exactly 256 minus the coverage. Blaze uses that weight and preserves the entire destination pixel at zero coverage. Painting 48 pages each of Moby-Dick and War and Peace used about 5% and 10% less CPU in the Qt 5.2 ARM emulator. Their page pixels matched.

On little-endian 32-bit ARM with NEON, Blaze blends eight pixels at a time. It subtracts the product of the channel and coverage from the channel shifted left by eight, then shifts the result right by eight. This gives the same integer rounding as the scalar loop. Short rows and the last one to seven pixels of a row use the scalar loop.

**Code:** the bitmap overload of `LVColorDrawBuf::Draw` in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp).

**Upstream:** present upstream. We checked the blending formula in the pinned source.

### Blend eight image pixels at once

**Summary:** Blaze clips each 32-bit image row once. On little-endian ARM32 with NEON it blends groups of eight adjacent pixels in normal mode. Rows with a horizontal index map, inverted images and the last one to seven pixels use the scalar blend.

An alpha of 255 means transparent in CREngine. A transparent group leaves the destination and the visible image flag alone. An opaque group copies all eight pixels. For a mixed group, each channel uses the same weighted sum and rounded division by 255 as `ApplyAlphaRGB`. A transparent destination takes the source pixel, including its alpha. A transparent source always leaves the destination alone.

**Code:** `blendImageGroup` and `LVImageScaledDrawCallback::OnLineDecoded` in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp).

**Upstream:** present upstream. In the 32-bit path, `OnLineDecoded` checks the clip and blends one pixel at a time. Upstream `ApplyAlphaRGB` divides by 256. The reference for the NEON comparison was [Blaze's scalar blend](#alpha-blending-rounds-by-255-instead-of-truncating-by-256), which rounds the result of division by 255.

### Stop at the first ink when checking word overlap

**Summary:** the horizontal overlap check stops scanning a glyph row once it finds the edge.

The formatter checks the distance between words from different text nodes. It scans each bitmap row from the edge facing the other word, updating that row and the nearby rows used for vertical clearance. Upstream continues scanning if another glyph already set a more extreme edge on the current row. Later pixels cannot improve any of the affected rows once the first qualifying pixel has been applied.

**Code:** `LVHorizontalOverlapMeasurementDrawBuf::Draw` in [lvdrawbuf.h](crengine/include/lvdrawbuf.h).

**Upstream:** present upstream. Both row scans in the pinned header stop only when the current row sets a new extremum.

### Vertical glyph origins

**Summary:** Blaze keeps up to 2,048 vertical glyph origins per large vertical font during measurement.

HarfBuzz asks FreeType to load a glyph on a vertical origin cache miss. Frequent Japanese characters compete for the same entries. A HarfBuzz sub-font caches the exact origin from its parent and delegates the other metrics to that parent. It checks the glyph number on each lookup. A different parent, a new font serial or a font cache clear discards the table.

The table takes 24 KiB and is allocated only when measuring top-to-bottom runs of at least two characters with hyphenation disabled, using a font that has vertical metrics and at least 2,048 glyphs. Fonts with variation coordinates or synthetic HarfBuzz styling use the original path.

**Code:** [vertical_origins.h](extensions/vertical/vertical_origins.h) and `measureText` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** not upstream. Upstream has no vertical writing support.

### Reuse short right-to-left shaping runs

**Summary:** a font face reuses HarfBuzz results for complete right-to-left runs of two to eight characters.

Measurement and painting add the same codepoints with consecutive cluster numbers and no surrounding text. Each cache entry keeps the complete glyph and position arrays, including missing glyphs that trigger fallback. A hit requires the same codepoints, segment properties, buffer flags and font serial. Changing shaping features or clearing the face cache drops all entries. Each face allocates at most 64 entries as needed. On the Hebrew fixture, changing the font size took about 12% less CPU in the Qt 5.2 ARM emulator. The Arabic fixture gained about 2%.

**Code:** `shapeShortRtlRun` in [fast_shaping.inc](extensions/fast_shaping.inc), called from measurement and drawing in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** not upstream.

### Shape a single character once

**Summary:** each face keeps up to 32 results for runs that start with one character and produce one glyph.

Fallback fonts can see the same isolated character many times during layout and paint. The cache keeps its glyph and position, including a missing glyph so the caller can continue through the fallback chain. Its key includes the character, the HarfBuzz font serial, segment properties and buffer flags. A font cache clear or a change to shaping features drops the entries. On a Japanese desktop reflow fixture the cache avoided about one million shaping calls. This measures work over repeated layouts.

**Code:** `shapeSingleGlyph` in [fast_shaping.inc](extensions/fast_shaping.inc), called from measurement and drawing in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** not upstream.

### Line breaks are kept when a paragraph reflows

**Summary:** a paragraph that is formatted again with the same text and language does not run libunibreak again.

The document keeps the break decisions of recent paragraphs, keyed by text, language, `line-break` and `word-break`. A new width or font size then reuses them. It covers paragraphs of one text node with up to 2048 characters, in 127 slots, so a document keeps at most 127 × 2048 characters. A reflow of a test fixture took about 6% less CPU, a steady 10 ms. On an ordinary book (Trevelyan's Type Tester) the cache was used, but the gain was too small to see.

**Code:** `paragraphBreaks` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), declared on `ldomDocument` in [lvtinydom.h](crengine/include/lvtinydom.h).

**Upstream:** present upstream.

### Read stored text without a temporary string

**Summary:** Blaze decodes a text node directly from its storage chunk.

The storage manager checks the item type and byte span before decoding. Short strings fit in a stack buffer. On longer runs, the decoder widens eight ASCII bytes together and uses the existing UTF-8 conversion for other characters. It stops at a zero byte or an incomplete sequence. Above 4,096 bytes it uses the original exact-size conversion. Callers that need the bytes still get a separate string.

**Code:** `getTextItem` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and `decodeStoredText` in [lvstring.cpp](crengine/src/lvstring.cpp).

**Upstream:** present upstream. For a stored text node, `ldomNode::getText` passes the `lString8` returned by the storage manager to `Utf8ToUnicode`.

### Convert ASCII runs in the XML reader and text store

The XML reader widens eight ASCII bytes at a time when both buffers have room. A high bit sends the next character through the existing UTF-8 decoder, including its handling of incomplete sequences and paired surrogates. The text store does the reverse for groups of eight ASCII characters. The byte count uses the same four thresholds as the encoder, including its one-byte replacement for values beyond the four-byte range.

The changes are in `Utf8ToUnicode`, `Utf8ByteCount` and `UnicodeToUtf8` in [lvstring.cpp](crengine/src/lvstring.cpp). Upstream converts these runs one character at a time.

### Copy a plain paragraph in batches

**Summary:** Blaze fills the source indices and wrap flags of a single Latin text fragment in separate loops.

The formatter checks the character ranges and spaces before it uses the paragraph's break table. It collapses a leading or trailing space and keeps the original character offsets. Measurement can skip the search for script and font changes in that fragment. Once the opening word can no longer lock spacing, Blaze copies the interior advances and flags in a batch at normal word spacing. The last character still goes through the collapse check. Multiple spaces, special spacing, controls and other scripts still use the general loop.

**Code:** `copySimpleParagraph` and `measureText` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream. Even for a single plain fragment, `copyText` sets the source, character index and wrap flags in the character loop. `measureText` still scans the fragment for run boundaries.

### Breaks between ASCII letters and spaces

**Summary:** after language and CSS substitutions, Blaze handles a common transition in libunibreak 7.0 directly.

When the effective class is alphabetic and the last character was alphabetic or a space, only a space followed by a letter permits a break in this group. Blaze updates the previous and current input classes. It calls libunibreak for language overrides, special rule state, other characters and other library versions.

For a paragraph in one text fragment, Blaze checks the context once for a run of ASCII letters, spaces and common sentence punctuation. A letter can also break after an exclamation mark or question mark. The formatter keeps the effective class and both previous input classes for the next general step. Inside a longer horizontal fragment without a break table, it can also batch letters and single spaces. It does this only when CSS and the language leave these characters unchanged. English only substitutes dashes. Polish, Czech and Slovak can change a letter after a space, so they still check each character.

**Code:** `nextLineBreak` and `paragraphBreaks` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), and `keepsAsciiLettersAndSpaces` in [textlang.cpp](crengine/src/textlang.cpp).

**Upstream:** present upstream. After language and CSS substitutions, `copyText` calls `lb_process_next_char` for each ASCII letter and space.

### Check each float once per line

**Summary:** A line meets a positioned float if the line reaches its top and starts before its bottom.

The line includes both endpoints. A float excludes its bottom row. Blaze checks these intervals once per float because the left and right edges stay constant throughout its height. The same test applies to the overflow margins and the exclusion for a raised initial.

**Code:** `crossesLine` and `getAvailableWidthAtY` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream. `getAvailableWidthAtY` checks the floats at every row from `start_y` through `start_y + h`. The overflow margin calculation also scans row by row.

### Light formatting places a plain line as one word

**Summary:** during pagination, a line of plain text from one source fragment needs only one height and baseline calculation.

At fixed spacing the formatter finds the first advance that exceeds the available width, then searches backward for the last permitted break. It checks groups of advances in order because kerning can reduce the next advance. Objects, bidirectional text, CJK spacing and lines that allow space compression still use the full scan.

The first formatted word shares the allocation of its line. If the line needs more words, the formatter copies that first word to the usual growable array.

Blaze groups the words after line breaking. It keeps the word boundaries for links, mixed styles, bidirectional text, CJK, preformatted text, ignored characters and breaks that may require measuring a split ligature. Drawing formats the line again with all its words.

Light formatting also skips the backward scan of each word that counts glyphs for letter spacing. Only alignment needs the count. Lines that need alignment for inline boxes still get it.

On a Mac, median pagination time for War and Peace fell from 185 ms to 174 ms over 36 cold opens per build. Skipping the glyph count alone gave no clear gain.

**Code:** `addLineHorizontal` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream. We found the extra work by reading the pinned source.

### List items are numbered once

**Summary:** numbering a list is linear, not quadratic.

Each list item finds its number by counting its previous siblings, so a list of n items costs n² steps. Blaze numbers all items of a list once and keeps the numbers by data index. Ordinary lists of a few dozen items gain nothing that you can measure. Lists with thousands of items, such as an index or a glossary, gain the most. We did not measure it.

**Code:** `getListItemCounters` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and its use in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream.

### Hyphenation patterns load on first use

**Summary:** a language's hyphenation patterns load when text first needs them, not when the language is seen.

Upstream's `TextLangCfg` constructor resolves the hyphenation method, which loads the patterns, for every language tag in the book. A book that tags a few foreign words then loads their patterns too. Blaze resolves it on the first call to `getDefaultHyphMethod()`, which `softHyphenateText` also uses. The method is filled lazily without a lock, so it is not safe to format the same language on two threads for the first time at once.

**Code:** `TextLangCfg::getDefaultHyphMethod` in [textlang.cpp](crengine/src/textlang.cpp).

**Upstream:** present upstream.

### Font faces keep their registry id

**Summary:** `LVFontFace::id()` hashes the file path and the family name on every call. Blaze calculates the id once, when the registry stores the face.

Font selection compares ids many times while a document opens. A stored face does not change the values that the id depends on. On a Mac, this made opening one chapter of a novel 12% faster (median of five books).

On a Clara BW, the median time to open a chapter of *The House of the Arrow* fell from 699 ms to 650 ms (three openings per build). The test combined stored face ids, shared font files and HarfBuzz faces, style sheet reuse, a faster NCX page list search, direct text painting and reader controls prepared in parts. The test build also used a 2 MiB glyph cache. Blaze has since returned to 256 KiB. This test did not measure the effect of stored ids alone.

**Code:** `LVFontFace::id` and `LVFontFamily::addFace` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream. `LVFontFamily::addFace` stores a copy of the face. Each call to `id()` hashes the file path and family name and includes the face index and document ID.

### All sizes of a font share one file and one HarfBuzz face

**Summary:** each size of a font opened its file again and started with empty HarfBuzz caches. Blaze maps each font file once and gives every size the same `hb_face_t`. The faces of a collection share the mapped file, and each has its own `hb_face_t`.

The HarfBuzz face holds the shaping plans and the lookup caches, which do not depend on the size. FreeType reads the same mapped bytes through `FT_New_Memory_Face`. The font on the shared face has the usual `hb_ft` font as its parent and copies its scale, pixels per em, point size and variation coordinates and takes every metric from it, so the glyphs keep the positions that FreeType gives them. `hb_font_set_face` cannot be used for this: since HarfBuzz 15 it replaces the FreeType metrics with HarfBuzz's own. If the file cannot be mapped, HarfBuzz reads it into memory once. FreeType did that for each size. Each font holds its own references, and the font manager drops the list when it shuts down. Without that, the mapped files would keep the storage of a reader busy. Files without a usable SFNT face still go through FreeType’s file loader. A failed memory load drops the cached entry. The manager clears the list under the font lock. Embedded fonts do not share anything yet.

On a Mac, this made a font size change 16% faster when one chapter is laid out (median of five books). For a whole book, the change was too small to measure.

**Code:** `SharedFontFile` and `LVFreeTypeFace::loadFromFile` in [lvfntman.cpp](crengine/src/lvfntman.cpp), [shared_face.h](extensions/shared_face.h), with tests in [font_sources.cpp](../../../tests/unit/assets/font_sources.cpp).

**Upstream:** present upstream. Each new size loaded from a file opens its own FreeType face with `FT_New_Face`. `setupFace` calls `hb_ft_font_create` for that face.

### An unchanged style sheet is parsed once

**Summary:** opening a document sets the same user agent style sheet several times. Blaze keeps the parsed sheet when nothing that the parser reads has changed.

`LVDocView::updateDocStyleSheet` runs after most steps of loading. For one chapter of an EPUB, the same text was parsed four times. `lxmlDocBase::setStyleSheet` now remembers the text together with the values that a condition in the sheet can read: the DPI, the DOM version, the rendering flags and the file format. A sheet with a condition on the page or screen size, or with an `@font-face` rule, is always parsed again. The document forgets the text when it loads other name tables.

There are two smaller changes. The EPUB loader sets the file format before it sets the first style sheet, because the first parse was always thrown away. `substituteCssMacros` copies the text up to the next macro at once.

On a Mac, this made opening one chapter of a novel 6% faster (median of five books).

**Code:** `setStyleSheet` and `stylesheetKey` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), the media conditions in [lvstsheet.cpp](crengine/src/lvstsheet.cpp), `substituteCssMacros` and `LoadDocument` in [lvdocview.cpp](crengine/src/lvdocview.cpp), with a test in [css_class_index.cpp](../../../tests/unit/engine/css_class_index.cpp).

**Upstream:** present upstream. `updateDocStyleSheet` can skip an unchanged sheet after rendering. During loading, `setStyleSheet` clears the old sheet and parses the replacement before it compares the hashes.

### Reuse an open font when building the font catalog

**Summary:** a host that discovers fonts with FreeType can use the same open face to collect the engine's registration metadata.

Kobalt discovers families for the picker, then registers the selected files in family order. Upstream's `RegisterFont` opens each file again. Blaze can inspect a borrowed, single-face font during discovery and register its metadata later in the original order. The metadata includes variable axes and OpenType capabilities. It holds no open font file. Collections still use `RegisterFont` to enumerate every face.

Hosts that ship a fixed set of fonts can use [LVFontMetadata](crengine/include/lvfontmetadata.h) to record the same properties ahead of time. `describeFontFace` borrows the typeface name from the inspected face. `makeFontFace` copies the name and supplies the installed file path. This applies to global, single-face files at index zero. Kobalt uses the compiled data only when the verified file digest matches. Device and user fonts still use FreeType discovery.

Blaze exposes the existing `familyName` calculation to hosts through the same header. A static condensed font can have the same FreeType family as its regular face. Grouping by that name before registration hid the condensed option in Kobalt's picker. Discovery and registration now use the same width suffix. By inspection the recorded upstream revision also derives width suffixes in [lvfntman.cpp](crengine/src/lvfntman.cpp). The picker mismatch was specific to Kobalt.

**Code:** `InspectOpenFont` and `RegisterInspectedFont` in [lvfntman.cpp](crengine/src/lvfntman.cpp), used by [engine_document.cpp](adapter/engine_document.cpp).

### Font faces can register without opening their file

**Summary:** a host that already knows a face's family, weight and style can register it without opening the font file.

Upstream's `RegisterFont` opens every face of every font file with `FT_New_Face` when it registers the file, to read its family, weight, style and axes. Blaze adds `RegisterStaticFontFace`, which takes the file, the face index, the family, the weight and the italic flag from the host and opens nothing. The file opens when text first asks for a font instance of that face. Kobalt registers the faces of its 26 MB Noto Serif CJK collection this way, so a book in a Latin script never opens the collection. KOReader already keeps a cache of font metadata, which could feed this call.

It suits static faces only. A face registered this way has no variable axes, math, emoji or small caps capabilities, and its CSS generic family is always sans-serif. A test checks that Latin text opens without the collection, that a CJK character then loads it, and that the face metadata and the cache hash are the same as with `RegisterFont`. We did not measure the time saved.

**Code:** `RegisterStaticFontFace` in [lvfntman.h](crengine/include/lvfntman.h) and [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** not upstream.

### Folding text for search

Kobalt passes the same case setting to the block and pattern helpers. Both use the existing case handling in findText and ignore case by default.

**Summary:** Blaze reuses the buffer for combining marks and folds printable ASCII directly.

Upstream frees the canonical segment buffer whenever it flushes a segment. In ordinary prose this can allocate and free a buffer for every letter. Blaze resets its length and keeps the allocation until the end of the block. Printable ASCII has no canonical or compatibility decomposition and has combining class zero. Blaze flushes any preceding marks, lowercases ASCII capitals for case-insensitive searches, and appends the character with its original source offset. The same output function still collapses consecutive spaces.

On a Mac, preparing the search index for *Moby-Dick* took 68 ms before the change, 49 ms with buffer reuse, and 35 ms with both changes. For *War and Peace*, the same steps took 201, 146 and 107 ms.

**Code:** `flushFindTextCanonicalUnits` and `FindTextFoldContext::appendSourceChar` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream. We checked the pinned source and measured the change in Blaze.

### Script lookup for ASCII

**Summary:** ASCII characters get their script without a HarfBuzz call.

`measureText` and `addLine` call `hb_unicode_script` for every character. For ASCII, Blaze returns Latin for letters and Common for everything else. This is a small gain that we did not measure on its own.

Once a Latin run starts, the formatter scans printable ASCII up to the next fragment, control, mandatory break or measurement limit. Bidirectional paragraphs keep the full checks. When space widths are unchanged and the paragraph has no CJK text, the formatter stops checking for a single opening character once it has seen two.

**Code:** `koblazeUnicodeScript` and `measureText` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

### Cache of shaped words

**Summary:** each font face remembers shaped words and pair kerning, so common words are not shaped again.

Each face keeps a cache of shaped words and kerning by language, with up to 50,000 words for each language. Plain Latin runs are measured from that cache. A sample of them is still shaped with HarfBuzz, and the widths and flags are compared, to catch differences. The face clears its caches when font settings change. Kobalt also clears them when the layout of a whole book ends, to free memory (7 MB for a novel on a Mac). For that clear it sets `koblazeKeepShapingVerdicts`, and a face then keeps its failed flags and run counts: no layout follows, so the pages must draw with the shaping that measured them.

The cache stores complete records in blocks of 4,096 integers. A run can keep a pointer to the space record while the table grows. A face with many kerning pairs looks up printable ASCII pairs in a direct table. The cache keeps character flags in the unused bits of the shaping flags so that repeated words need no new character classification for spacing. After the first Latin letter, the word scanner can accept printable ASCII other than spaces without distinguishing letters from punctuation. For an exact hit between spaces with integer positioning and normal letter spacing, the cache can replay monotone pixel widths and flags, including kerning on both sides. A word that might cross the limit still checks each character. Fractional positioning and added letter spacing use the original advances.

A run that is not measured from the word cache is shaped without the `kern` feature, and its pair kerning comes from memory. A run with one pair that memory cannot kern is shaped again as a whole. Long runs nearly always have such a pair: a line break in preformatted text, or one pair in a line of Cyrillic. Each face therefore counts, for four classes of run length, how many runs could not use the memory. When that is three in four, it shapes the runs of that class once, as a whole, and tries one in thirty-two of them to notice a change. Only attempts count toward the failure rate. Counting skipped runs as failures could keep pair kerning off even when every later probe succeeded. The output is the same. On a Mac, with the cache on, a Cyrillic book opened in 268 ms where it took 315 ms, and a book of preformatted text in 186 ms where it took 272 ms. With the cache off they take 270 and 171 ms. The comparison of a sample of runs against HarfBuzz is unchanged.

The cache must fill before it saves time, so it only pays off in large books. On a Mac, with the cache turned off, a small book opened a little faster and a font size change took about a quarter less time, but a large book took about half again as long to open (330 to 485 ms). Kobalt therefore turns it on only for books with at least 250,000 characters of text, and for a part of a chapter with at least 60,000 (`fastShapingMinimum` and `fastSliceShapingMinimum` in [engine_document.h](adapter/engine_document.h)). The engine itself has no such limit: the host decides. This is a large change and needs a design discussion.

> We also tried seeding the cache with common words. It was not useful, but it probably deserves another look.

**Code:** [word_cache.cpp](extensions/word_cache.cpp), [fast_shaping.inc](extensions/fast_shaping.inc) and [shaping_options.cpp](extensions/shaping_options.cpp), compiled into [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** not upstream.

### Skip fonts that cannot cover a Japanese run

**Summary:** when a font has no glyphs for a run of kana, basic Han or selected punctuation, Blaze can measure the whole run with the next fallback font.

Blaze checks the Unicode character map for the full ranges, including decomposed kana and vertical punctuation. It only uses this shortcut with the OpenType shaper. It rejects fonts with AAT substitutions or GSUB rules that can use glyph zero. Each face remembers the result until the character map changes or the font cache clears.

The next face receives the original width limit and paragraph flags. Runs with combining marks, variation selectors, spaces, right-to-left direction, letter spacing or hyphenation use normal shaping. The pair kerning sampler still counts a failed probe when it would have tried to kern missing glyphs.

**Code:** `koblazeMissingCjkRun` in [fast_shaping.inc](extensions/fast_shaping.inc) and `measureText` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream. In the HarfBuzz path, `measureText` shapes the run with the current face before it sends missing glyphs to the fallback font. This applies even when the face lacks every character in the run.

### Lookups and draws start at the right spine item

**Summary:** the document keeps the top and bottom of each child of the node that holds the spine items, so a lookup by position and a page draw start at the right child and do not read the layout record of every spine item.

`ldomNode::elementFromPoint` and `DrawDocument` start at the root and test the layout record of every child of each block they enter. Below the root that is every spine item of the book. These records are spread over the whole record storage. In a book whose records do not all stay in memory, each walk reads most of the dropped chunks back from the cache file, and a page turn does several walks. Blaze keeps two numbers for each of these children: the largest bottom, with bottom overflow, of the children up to it, and the smallest top of the children from it on. A binary search gives the child to start at. The lookup skips only children that its first test rejects, so it finds the same node, also with floats that overflow and with children that overlap. The draw uses the rows only when no child is a float or has overflow, and then visits the children on the drawn rows. Any write to the layout record or the layout method of one of these children drops the rows. They are not kept in legacy block rendering, with partial rerendering, or for fewer than 16 children.

Measured on a Mac in a debug build, on a generated book of 400,000 elements in 400 spine items, which is over the limit at factor 4: a page turn (move, page start, link lookup and draw) took 3.1 ms at any place in the book, against 6.8 ms at 2 %, 12.2 ms at 50 % and 26.6 ms at 95 % with the walk. `koblazeWalkAllSpineItems(true)` gives the walk, and `engine.spine-item-rows` compares every lookup and every page image of the two.

**Code:** [child_rows.cpp](extensions/child_rows.cpp), `ldomNode::elementFromPoint`, `ldomNode::setRenderData` and `ldomNode::setRendMethod` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), `DrawDocument` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream.

### Dropping a saved chunk does not make the cache file stale

**Summary:** when a document over its memory limit drops chunks that are already in the cache file, the file is no longer marked stale, so the staged save does not start again.

`ldomDataStorageManager::compact` called `setCacheFileStale(true)` whenever the unpacked data passed its limit, before it looked at any chunk. `setCacheFileStale` also sets `_mapSavingStage` back to 0. In a document that is larger than the limit, every walk over the document drops chunks, so every page turn restarted the save. The save then wrote nothing, because `swapToCache` writes only chunks that are not saved and `CacheFile::write` skips blocks whose hash and size match, but it serialized and hashed everything again: 82 steps and about 5 ms on a Mac for a book of 160,000 elements, after each turn. Blaze marks the file stale only when the chunk that is about to be dropped has not been saved.

Found by counting the steps of `updateMap` after page turns, and the writes on the cache file stream (none). After the change the save takes one step.

**Code:** `ldomDataStorageManager::compact` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### An EPUB archive is opened once

**Summary:** a host that already has the book's archive open can pass it in, so the ZIP directory is read once.

Upstream's `LoadDocument` opens the stream as a ZIP archive in `DetectEpubFormat`, which reads the central directory and the `mimetype` entry, and `ImportEpubDocument` opens it again. Blaze adds an optional archive to `LVDocView::LoadDocument` and `ImportEpubDocument`. When the host passes one, `LoadDocument` skips the PDB and EPUB checks and `ImportEpubDocument` uses that archive. Without one, both work as upstream.

The saving is one read of the central directory for each opening, which matters for EPUBs with many entries on slow storage. Kobalt uses the parameter mainly to share one resource container between the parts of a book that it opens separately. We did not measure it.

**Code:** `LVDocView::LoadDocument` in [lvdocview.cpp](crengine/src/lvdocview.cpp) and `ImportEpubDocument` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream.

### EPUB 3 books with a second table of contents

When the EPUB 3 navigation document supplies the contents but no printed pages, the importer checks the NCX for a `pageList`. The XML parser reads the NCX once. Its document writer skips the contents of the top-level `navMap` and keeps the printed page labels and destinations. When tags in the skipped contents are unbalanced, the ordinary DOM writer reads the NCX again and applies its usual recovery.

Most books have no page list. The importer therefore searches the bytes of the NCX for the word `pageList` first, and parses the file only when it finds it. On a Mac, this made opening one chapter 2 to 4% faster in four of six books.

**Code:** [ncx_page_list.h](extensions/ncx_page_list.h) and `ImportEpubDocument` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream.

## Features

### Vertical writing

**Summary:** `writing-mode: vertical-rl` and `vertical-lr`, with pages that can each use their own writing mode.

Blaze lays out and draws vertical text for Japanese books. This includes upright and rotated glyphs, ruby, emphasis marks (`text-emphasis`), tate-chu-yoko, logical CSS properties, and borders and backgrounds in vertical boxes. A horizontal fragment in a vertical book, such as an author biography, gets horizontal pages. Each page records its writing mode for drawing and hit testing. The layout follows JLReq and the JFM model of LuaTeX-ja. A change in column direction between chapters starts a new page even when both chapters are vertical. Sideways writing modes remain unsupported.

Blaze treats `text-orientation: sideways-right` as `sideways`. The [rotation buffer](extensions/vertical/lvfntman_vert_buffer.h) in [lvfntman.cpp](crengine/src/lvfntman.cpp) includes the ink of each rotated glyph within the screen clip. A buffer limited to the font height and advance cut off descenders and the end of a word. Growing the buffer leaves the baseline and advance unchanged.

Each chapter has its own writing mode. Blaze takes it from the `html` or `body` of the chapter, then from `primary-writing-mode` in the book's metadata. Without either, a chapter is vertical only when all its text is. Each layout finds this once per chapter, before a chapter slice hides any of the text (`koblazeChapterWritingMode`). Headings and images without a mode do not count. The original support looked for the first vertical element among 64 nodes and used its mode for the whole book. That had three faults, all reproduced with synthetic books. Chapters without a declaration turned vertical, and one vertical poem could turn an English book. When the search missed a vertical chapter late in the book, its pages were too long and lost columns. A table with its own mode was drawn over the text.

A block, table, table cell, float or inline block can cross the writing mode around it. Blaze lays it out as a separate box, places it in the flow, and does not divide it over pages. The box ends at its longest line, or at the size that the book gives it. A page with a box keeps its vertical spacing when the reader spreads or centers lines. A note keeps the place that its style gives it. A box with at least five changes between horizontal and vertical on its path to the root, or a cell with at least four, is laid out once, at full length, because finding the best size takes several layouts for each level. Text selection, taps, links and highlights work inside it. A block that does not fit on one page gets pages of its own. So does a block with a page note or a page break inside it, because a box can hold neither. A crossing table cell sets the height of its row, and gets longer lines when its column is too narrow. In a row that is taller than a page it starts at the top, and the page ends where no cell has text. A block that crosses its cell stays in one piece there. A vertical list item with an outside marker in the main text gets a page of its own, because a horizontal list has no room above the item for the marker. When a chapter is vertical only because all its text is, a vertical element inside it does not cross anything. An inline element without `display: inline-block` stays in the direction of its line. Compared with the CSS Writing Modes tests of web-platform-tests.

An inline block in vertical text widens its column to its own thickness, and the text beside it is centered in the column. The original support kept the width of one line, unless the block held an image and was alone in its paragraph. An inline block with several columns, or around a horizontal block, covered the column before it or disappeared. Ruby still overhangs into the gap between the columns. Reproduced with synthetic pages.

For mixed writing, [orthogonal_box.h](extensions/vertical/orthogonal_box.h) swaps the two axes for selection and hit testing and mirrors only right-to-left columns. [lvrend.cpp](crengine/src/lvrend.cpp) resolves logical sides again when the column direction changes and uses the surrounding flow for wrapper margins. Floats contribute to the used column length. Undeclared chapters with only boxes use horizontal layout. [chapter_layout.cpp](extensions/chapter_layout.cpp) retains a crossing box at a slice boundary for its trailing margin and break. [page_spacing.cpp](extensions/page_spacing.cpp) distinguishes a bounded slice from a chapter ending when centering columns.

[lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp) records the first reference’s writing mode for an in-page note. [lvrend.cpp](crengine/src/lvrend.cpp) changes the note’s axes without forcing page breaks around it and applies them to its block padding, borders, backgrounds, list markers and inline pads. The [render rectangle](crengine/include/lvstyles.h) stores the mode beside the 30-bit language node index. [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and [vertical_boxes.cpp](extensions/vertical/vertical_boxes.cpp) use those axes for drawing, hit testing and selection even after the formatted paragraph leaves the cache. Otherwise a crossing note can fall outside the clip, paint borders on the wrong axes or miss its visible backlink.

In vertical books, page notes and their separator run down the left side of a `vertical-rl` page and the right side of a `vertical-lr` page. Blaze uses the width of each note fragment to position both the text and its links. Pages that contain only continued notes keep the writing mode of the previous page. Using the bottom of the page hid vertical notes.

Many Chinese fonts have no vertical metrics or vertical glyph forms. Blaze then gives each glyph a slot of one em and places it by the em box, and turns brackets clockwise. HarfBuzz and FreeType derive the missing metrics from the line height and the ink of each glyph, which moved punctuation into the next character and pushed `一` to the top of its slot. Traditional Chinese fonts center `、。，．` in the em square. Blaze reads the position from the outline and gives centered punctuation a full slot instead of the half-em slot from JLReq. It keeps a font's own `、` and `。` when the font replaces them for vertical text or centers them. Simplified Chinese and Japanese fonts without vertical forms leave these marks in the lower left corner, so Blaze moves them to the upper right. Chinese text has no extra space after `！` and `？`. Ideographs after Extension G stay upright. Reproduced with the bundled Traditional and Simplified Chinese faces and with copies of them without the vertical tables.

Symbols such as `℃`, `★` and `※` stand upright, as Unicode specifies in UAX #50. Halfwidth katakana lie on their side. Combining marks and variation selectors stay with the character that they change. The curly quotation marks of Chinese fonts get the half-em slots of brackets.

[lvtextfm.cpp](crengine/src/lvtextfm.cpp) reports vertical rules at the trailing edge of each column. A border can stop at the longest column, so the rule ends there too. A float can shorten a page-wide rule.

Sideways runs retain their text direction and keep regional quotes and tone marks with the run. [lvfntman.cpp](crengine/src/lvfntman.cpp) measures and draws combining tails without an extra advance, counts fallback advances along the writing axis and rotates inserted hyphens and color pixels.

The CJK bold threshold follows a lighter base weight, and the primary and nominal fallback caches account for that adjustment. Each fallback passes the requested weight to the next face, even when its own available weights differ.

[lvstsheet.cpp](crengine/src/lvstsheet.cpp) accepts a color before or after an emphasis style and applies priority to both. The shorthand resets omitted components to `none` or `currentColor`. [lvtextfm_vert.cpp](extensions/vertical/lvtextfm_vert.cpp) places marks relative to the text, including in columns widened by images, and adjusts their color in night mode. Inline backgrounds include larger descendants and the space taken by hidden children. Joined emoji can include BMP symbols. Extended Bopomofo shares the ideograph spacing rules, while supplementary variation selectors do not.

The pinned upstream passes letter spacing to the font but has no emphasis painter. Reading the Blaze painter showed that it added individual character widths, so marks fell behind letters as the gaps grew. Horizontal and sideways text with letter spacing now uses the measured cluster positions for the marks, including spacing added by justification. Marks on fully visible horizontal lines use the same overflow clip as glyphs so dots below the last line remain visible when space allows.

Spacing follows JLReq in more places than in the original support. Tate-chu-yoko and ruby groups are spaced like ideographs, so they get the half em after `、` and before `「`. Latin text next to punctuation is spaced like an ideograph, without the quarter em that separates it from ideographs. Line breaking and drawing share one spacing function. A column does not start with a middle dot, colon, `！` or `？`. Emphasis marks are half the size of the text and skip punctuation. Text with ruby gets no marks, because they would cover the ruby or touch the next column. The `text-emphasis-style` property works as well as the shorthand. Justification also stretches the space next to ruby. All of this was reproduced with synthetic pages.

A comparison of the same pages in WebKit and Chromium found more differences. Where both agreed with each other and with UAX #50 or JLReq, Blaze now does the same:

- `＜` and `＞` turn with the text. Arrows and mathematical operators are set solid.
- Superscript moves to the right and subscript to the left, within the column and without the quarter em around Latin text. An underline moves with superscript.
- A Latin reading in ruby takes the length of its letters on their side, not one slot for each letter.
- `text-orientation: upright` and `sideways` work and are inherited. They were parsed but not used. A space between upright letters takes a full slot.
- Tate-chu-yoko that is much wider than the column, such as `113`, gets a smaller font. It was drawn over the lines beside it.

Other faults in the original support:

- A variation selector after an ideograph counted as a Latin letter in horizontal text, which left half an em after the ideograph. It now stays in the word of its ideograph. Reproduced with a synthetic page.
- Joined emoji had gaps between them. The joiner is now part of the emoji before it, and is not drawn as `?` when no font has it. Reproduced with a synthetic page.
- A dakuten or handakuten that the font cannot combine with its kana, as in `さ゚`, was drawn over the next character. A mark in another element than its character was misplaced as well, and a variation selector there left a gap. Marks are now placed over the character before them. An accent in another element than its Latin letter is centered on that letter, in horizontal text too. Reproduced with synthetic pages.
- Hangul that is stored as separate letters (conjoining jamo) lay on its side. It now stands upright like whole syllables, as UAX #50 specifies, and is spaced like them in horizontal text.
- Measuring and word splitting forgot the script of the first character after a change of element or font. The next script was then shaped together with it. Hangul letters after an ideograph took three slots instead of one. Reproduced in vertical and horizontal text.
- The Bopomofo tones `ˊ`, `ˇ` and `ˋ` were turned, took a slot of their own and could start a column. They now stand upright to the right of their symbol, as CLREQ describes, and take no space. The neutral tone `˙` stays with the symbol after it. Beside Latin letters these characters are still letters, which now get their own width. Reproduced with the bundled Traditional Chinese face and STKaitiTC.
- Emphasis marks looked up their font by name only, which misses a font that is embedded in the book. Found by reading.
- Private use characters, which Chinese books use for rare ideographs, lay on their side. UAX #50 sets them upright. Reproduced with a reader's book and fonts.
- STKaitiTC gives about 40 rare ideographs a wrong vertical origin, which drew them on top of the character before. Blaze ignores a vertical origin that puts the middle of the ink outside the slot, and uses the em box. Reproduced with the same book.
- List markers were placed at the end of the page. They now stand just above their item, in its column.
- The default style sheet `html5.css` had `margin-block-start` and similar properties written as `margin-top`, which is only right for horizontal text. In vertical text, the space between paragraphs and headings became an empty space at the top and bottom of each column, and quotes and lists were not indented. The style sheet now uses the properties of the HTML specification, and `-cr-special` works with `padding-inline-start` and `padding-inline-end`. The same applies to Kobalt's own rules for paragraph spacing, page notes and page margins. Horizontal text does not change. Reproduced on a Kobo Clara BW.
- A copied style lost its writing mode, text orientation, tate-chu-yoko and emphasis marks. Tables with collapsed borders, floats and images copy their style. A horizontal table in vertical text and vertical cells then had the wrong direction. Reproduced with synthetic pages.
- An image with a `height`, or a floated image, took its height from the width of the page in vertical text. This left up to half a page empty. A floated image that reached the end of a page was drawn again on the next page, over the text. Reproduced with Kusamakura from the EPUB 3 samples and with synthetic pages.
- The text of a table cell in a vertical chapter wrapped at the end of the page, not at the end of the cell, and overlapped the next cell. The table also used the width of the page as its length, and a page break could cut a tall row through its text. A break can still cut a row in vertical text when the lines of its cells do not line up. Reproduced with synthetic pages.
- The width of vertical text was measured with the letter widths of horizontal text, without the space between ideographs and letters. A phrase could be longer than its own cell or float and wrap. Reproduced with synthetic pages.
- In vertical text, the background and border of an inline span filled the column. Increasing line spacing made a box around a single character wider. Each span now uses its own font size, padding and borders. A nested span can change the background without covering the outer border. A leading superscript or subscript does not shift the parent box. Reproduced with synthetic pages in both vertical writing modes.
- The border and background of a table, float or inline block in vertical text could run to the end of the page. The background of a float then hid the text after it. Reproduced with synthetic pages.
- Text after a wide image in the same vertical line ran off the page and was lost. The line counted the height of the image, but the text started after its width. Reproduced with synthetic pages.
- An image in a vertical table could be wider than the page, because its limit was the length of the column. The cell next to it then had no room for its text. Reproduced with synthetic pages.
- A float in vertical text was drawn beside the space that it reserved. A block with vertical text beside a float could not be tapped below the width of the page. Reproduced with synthetic pages.
- Text in a float or inline block that was longer than the CSS width, or than the width of the page, was drawn over the text beside it. The box now reserves the length of its columns. Reproduced with synthetic pages.
- A tap below the CSS `width` or `max-width` of a block in vertical text found nothing. That width is the thickness of the block, not the length of its columns. Reproduced with synthetic pages.
- CSS `initial-letter` in vertical text was cut off at the edge of the page. It stopped the program when the letter was longer than its paragraph. It measures horizontal lines, so vertical text now ignores it. Reproduced with a synthetic page.
- An element with a writing mode of its own got its default margins from the mode of its parent. The style sheets are now applied a second time to such an element.
- When Blaze applied the style sheets a second time, it leaked the temporary styles from the first pass. Both passes now release the styles for `::before`, `::after`, `::first-letter` and `::first-line`. Reproduced with LeakSanitizer on a synthetic EPUB. Upstream applies the style sheets once.
- A centered or right-aligned column with Latin text or punctuation was placed before its spacing was added, so it stood too low.
- A full vertical page put all its leftover space after the last column. When that space is too narrow for another column, it is now split over both sides. A page that ends early, such as the last page of a chapter, still starts at the leading margin, right for `vertical-rl` and left for `vertical-lr`. The page splitter calculates the shift and cached pages store it.
- The font manager dropped the fallback fonts of vertical text after each layout, so drawing the first page searched for them again. It now keeps them until the document closes or the fallback fonts change.
- Characters from a fallback font inside a rotated word left their column. They now share the baseline of the word.
- The last fallback font drew a variation selector as `?`. This also applied to horizontal text.
- An apostrophe split its word, and fullwidth quotation marks got too little space in a Latin paragraph.
- Tate-chu-yoko is centered on its digits, not on the line height of the font. The correction for overlapping italic text no longer pushes it away from the next character.

Blaze adapted the Japanese vertical writing support from [m-tky/crengine](https://github.com/m-tky/crengine/), a fork of KOReader's CREngine.

Vertical runs use fallback fonts at their nominal size, without x-height matching. Reusing one font at each place in the fallback chain cut the paint CPU time of mixed-script vertical text by about a quarter. The font manager now keeps the two most recent matches at each place so that ruby text and body text can alternate sizes without another registry lookup. When a run continues to the next fallback, the manager checks the last index against the current list and face name before scanning from the start. The list excludes duplicate names.

**Code:** [extensions/vertical/](extensions/vertical/), `GetNominalFallbackFont` in [lvfntman.cpp](crengine/src/lvfntman.cpp), and the `Blaze:` comments in [lvrend.cpp](crengine/src/lvrend.cpp), [lvtextfm.cpp](crengine/src/lvtextfm.cpp), [lvfntman.cpp](crengine/src/lvfntman.cpp), [lvtinydom.cpp](crengine/src/lvtinydom.cpp), [renderutil.cpp](crengine/src/renderutil.cpp), [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp) and [lvdocview.cpp](crengine/src/lvdocview.cpp).

**Upstream:** not upstream. Upstream has no `writing-mode` support.

### Flexbox

**Summary:** common `display: flex` and `inline-flex` layouts.

Horizontal rows support wrapping, grow and shrink factors, `flex-basis`, percentage widths, gaps, main-axis alignment, cross-axis alignment for single lines, and auto margins. Forward columns stack their children and can center short content. `@supports (display: flex)` stays false, because general nested layouts and fragmentation of side-by-side items are not supported. See [Flex layout](../../../doc/engines/blaze.md#flex-layout) for the full list.

**Code:** [flex_rows.inc](extensions/flex_rows.inc), `css_d_flex` in [cssdef.h](crengine/include/cssdef.h), and the `Blaze:` comments in [lvrend.cpp](crengine/src/lvrend.cpp) and [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** not upstream.

### EPUB manifest fallbacks

**Summary:** Blaze follows manifest fallbacks for unsupported chapters, scripted chapters and embedded images.

The importer checks archive entries without decoding images. It caches the choice separately for chapters and images. If no static chapter is available, Blaze uses the first readable scripted chapter in the chain, even after an unsupported spine item or in a cycle. Each spine slot keeps its own identity, even when several slots share a fallback. Direct links take precedence over fallback aliases.

**Code:** [spine_fallback.h](extensions/spine_fallback.h) and `ImportEpubDocument` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream. Reading `ImportEpubDocument` at the pinned revision showed that it adds the original manifest item directly to the spine.

**Last check.** In relaxed mode, [`9e30c938`](https://github.com/koreader/crengine/commit/9e30c9385a93a639fda2042eeac8f5690d4d258b) follows up to eight manifest fallbacks when a spine item fails to parse. Blaze also prefers static alternatives for scripted chapters and resolves image fallbacks separately.

### EPUB typography

**Summary:** Blaze supports manual soft hyphens, full-width text, emphasis and underline positions.

The [CSS parser](crengine/src/lvstsheet.cpp) accepts `-epub-word-break` and the EPUB spellings of the typography properties. Manual hyphenation uses only declared opportunities unless the reader overrides the publisher. [Layout](crengine/src/lvrend.cpp) converts Latin text and digits to full width on a copy so search, selection and saved offsets still use the source. The [formatter](crengine/src/lvtextfm.cpp) and [vertical formatter](extensions/vertical/lvtextfm_vert.cpp) place the requested mark and color above or below horizontal text and on either side of vertical text. Underlines can clear descenders or follow the specified side of a column. [Style records](crengine/src/lvstyles.cpp) store the additional paint fields only when needed.

**Upstream:** not upstream. We checked the property and value tables and formatter in the pinned revision.

### AVIF and JPEG XL images

**Summary:** Blaze loads static images and the first frame of an animation.

[LVCreateStreamImageSource](crengine/src/lvimg.cpp) recognizes the signatures and creates an [EPUB image source](extensions/epub_image.h). The [shared decoder](../../publication/epub_raster.cpp) limits header reads to 1 MiB, encoded data to 32 MiB and images to 16 Mi pixels. It checks for cancellation and uses one decoding thread. Blaze inverts the alpha channel when it copies the pixels.

**Upstream:** not upstream. The pinned image factory has neither decoder.

### Paragraph breaks for justified prose

**Summary:** Blaze can move a word to the next line to avoid large gaps several lines later.

Basic is the default and fits one line at a time. In debug mode readers can opt into Smart. It starts with those breaks, including any permitted automatic hyphens. It skips paragraphs that actually fit in one or two lines. Adding the first two line widths together can underestimate the line count when a word cannot be split.

The first pass keeps the original line count. At each boundary it tries the fullest whole-word break and up to two earlier ones. When the computed style permits automatic hyphenation, it can also compare the last two legal splits of the word at that boundary from the same dictionary lookup. If the next word offers no split, it can try splitting the last complete word to make room for text moved down from above. The formatter supplies the language, exceptions, minimum fragments and spacing threshold. Only the leading fragment includes the hyphen width. Only selected splits get drawing flags. Words spanning styles and breaks inside shaping clusters remain subject to the ordinary formatter's restrictions.

Both passes cube the ratio of unused width to the measured natural width of all adjustable spaces on the line. A lone word pays for its unused margin in units of the paragraph's mean space width. It counts separately and contributes no gap statistics. The last line has a ragged edge, so its unused space costs nothing. A loose line would more than double the natural spacing on average. A very loose line would more than triple it. Tracking, hanging punctuation and varying space widths can change the gaps on the rendered page.

Starting at the last line, the first pass retains four low-cost continuations per starting point. Both passes discard partial paths that already exceed either loose-line count of their reference layout. Ties use the source position in the search and its rank. The search compares surviving complete paths in cost order, so a failed check need not force ordinary wrapping. Keeping four can still miss a better combination.

A first-pass change must lower the variance of relative stretch without increasing the largest addition per gap in pixels or relative to natural spacing. With or without hyphenation it cannot increase either loose-line count, single-word lines or consecutive hyphen pairs. The larger reduction in the two loose-line counts limits extra hyphens. Before accepting extra splits, Blaze tries tightening the ordinary layout to resolve loose lines without them.

If loose lines remain, a second pass tries up to two earlier and three later boundaries around each chosen break. It uses the same dictionary points and retains four prefixes per endpoint. Tightening doubles the cost input before cubing it. Each space at least four pixels wide can give up one pixel. The allowance per line is 3/32 of the opening font size, rounded to the nearest pixel and bounded between three and six pixels. The line builder shortens the last eligible spaces.

A tighter layout must reduce at least one loose-line count without increasing the other, the peak stretch, the widest gap addition or the counts of lone words, hyphens and adjacent splits. It cannot introduce a split immediately before the final line, a single-word ending or an ending shorter than 12% of the measure. Total absolute relative adjustment cannot increase, including tightening on the last line. At the same length, variance must improve on the first pass. A paragraph shortened by one line must improve on ordinary wrapping. This allows a shorter layout to replace a set of uniformly loose lines.

Blaze counts jumps between adjacent justified lines with at most 50% extra space on one and over 100% on the other. A line without adjustable gaps interrupts the sequence. A qualifying plan that keeps or reduces the jump count takes priority at either length. Otherwise each extra jump costs one unit, equivalent to doubling every space on one line. The penalized score must still beat the reference. Blaze scores jumps only on completed second-pass paths.

The search uses fixed storage for up to 2048 characters, 256 words and 64 lines. It requires ordinary breakable spaces, a fixed measure apart from indentation and no user-selected space condensing. Unsupported paragraphs take the ordinary path before the first line is emitted. Light and full formatting use the same plan.

Smart enables `BLOCK_RENDERING_BALANCE_JUSTIFIED_PROSE`. The rendering hash includes this flag and `createFormattedText` copies it to each formatter. The [stylesheet parser](crengine/src/lvstsheet.cpp) ignores the preference when evaluating `-cr-only-if: full-featured`. Layout version 57 rebuilds page starts because the mode and revised search can change line counts, even when only the publisher requests justification. Parsed books remain compatible.

**Code:** `processParagraphHorizontal` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), [paragraph_breaks.inc](extensions/paragraph_breaks.inc) and [paragraph_search.h](extensions/paragraph_search.h).

**Upstream:** not upstream. By inspection, `LVFormatter::processParagraph` selects each line in turn.

### Keep footnotes with their references

Blaze reserves space for the note before placing the lines that cite it. If the lines and note fit together on a fresh page, the splitter can move them there as a group. The group already includes lines protected by the paragraph's widow and orphan rules.

Adapted from [juev’s `0011-keep-fitting-footnotes.patch` in Perigee](https://github.com/juev/perigee/blob/7b117606ea4640c2454355bada5a6424aba886a1/engine/src/main/cpp/patches/0011-keep-fitting-footnotes.patch) ([PR #276](https://github.com/juev/perigee/pull/276)). Blaze uses the page's writing direction and keeps the existing body line groups. For notes spanning pages it tries to keep at least two lines on each side of a break. A page containing only notes needs no separator. The layout hash and page estimate change only with page notes enabled.

Unlike Perigee, Blaze can split a note that fits on a page alone if it cannot fit beside the protected lines that cite it. Notes of up to four lines stay together if they fit on a page. For longer notes, starting the note beside the reference avoids a turn to a page of just the note.

By default, Blaze allows longer notes to split if moving the protected lines would leave more than 33% of the page empty. Enabling Keep footnotes together removes this exception. Only visible lines count towards the line limits. The height of a fragment includes the space between its paragraphs. When a group cites several notes, the splitter allows for the full height of each earlier note before deciding whether the next can start.

The page splitter gets this choice from the document, so each layout uses its own value. The choice changes the render hash only when page notes are on.

Tested with a synthetic EPUB in which the first of three note lines appeared on the citing page and the remaining two appeared below unrelated prose. The [splitter tests](../../../tests/unit/engine/layout_interrupt.cpp) cover exact fits, protected lines, repeated links, vertical writing and oversized notes.

**Code:** [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp), [lvdocview.cpp](crengine/src/lvdocview.cpp) and [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** at `a459d926`, the splitter places the main lines first, checks whether the first note line fits and can split the note after any line. Verified by source inspection.

### Thai line breaks without a dictionary

**Summary:** emergency wrapping of Thai text keeps leading vowels and attached marks with their consonant.

When a Thai line has no legal break, Blaze breaks between letter groups, not inside one. It still uses breaks that the book gives, such as zero-width spaces. Without word segmentation, a word can still be split.

**Code:** `insideThaiLetterGroup` and the wrapping code in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** not upstream.

### Small caps by script

**Summary:** native small caps are used for each character's own script, and synthesized small caps keep the selected face.

Upstream's `8d29401c` covers part of this. For all small caps in a font with `smcp` but no `c2sc`, it maps capitals to lowercase, so that the font's own `smcp` turns them into small caps. Blaze does the same, but decides for each character. On top of that, Blaze adds these points:

- A character uses native `smcp` or `c2sc` only when the font has the feature for that character's script and language. Upstream decides once for each face, for any script.
- A capital that the font does not have falls back at its original size.
- Uncased letters keep their normal size. The pinned upstream code uses the hyphenation flag `CH_PROP_LOWER`, which also covers uncased letters. We reproduced the smaller glyphs in Blaze with Hebrew ש and Devanagari ह.
- Combining marks stay in the small caps run with their base.
- Synthesized small caps use the face that is already selected, with all its variations, so an embedded face is not lost.

A test removes `c2sc` from a copy of Noto Serif and checks that all small caps then draw the font's own small caps (`embeddedSmallCaps` in [fallback_styles.cpp](../../../tests/unit/engine/fallback_styles.cpp)).

**Code:** `hasNativeCaps`, `hasOwnGlyph` and `LVFontSmallCapsTransform` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** partly upstream, through `8d29401c`, as described above.

**Last check.** CREngine keeps the selected embedded face in [`8d7f5993`](https://github.com/koreader/crengine/commit/8d7f5993268e3220b2a933286f3cf82348df61fd) and handles uncased letters and combining marks in [`3a283d3e`](https://github.com/koreader/crengine/commit/3a283d3ea899807b0d48a8dde5524757b36c6caf). Blaze also checks which features the face supports for the script and language and whether it covers the capitals it needs.

### Blue-noise dithering of individual images on a 32-bit page

Blaze lets a reader using a 32-bit draw buffer dither a picture without changing the antialiasing of the text beside it. The reader enables `setDitherImages` on the buffer and passes `true` for the pictures to dither. On a color display, all three channels use the same rounding threshold to keep grays neutral. The default buffer keeps the full colors.

The draw callback applies the [128 × 128 blue-noise pattern](../../render/blue_noise.h) to each row after scaling and alpha blending. Opaque rows on ARM use NEON to process eight pixels at once. The scalar path skips fully transparent pixels so that text or a background showing through an image keeps its original shades.

An image that fills a page alone can use display dithering. If a caption or second picture follows, the reader dithers the first image before painting the next element. `OnImageDrawn` reports how many rows were drawn. `OnImageAlphaRow` lets the reader record fully transparent pixels in a one-bit mask allocated only when the deferred image has a hole. Partly transparent pixels are shaded after blending.

On color panels, the reader checks small images after blending and before dithering. When the image covers less than a tenth of the page and no pixel has visible color, it uses grayscale dithering. This keeps small channel differences in gray JPEG ornaments from rounding to a visible color step and triggering a full update.

**Code:** `LVImageScaledDrawCallback` and `LVColorDrawBuf::Draw` in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp), and `PageDrawBuffer` in [engine_document.cpp](adapter/engine_document.cpp).

**Upstream:** not upstream.

### Images in navigation labels

**Summary:** table of contents entries that are only an image get a label and keep the image.

Blaze joins text and image alternatives in document order, treating `<br/>` as a space before collapsing whitespace. We reproduced an extra space before the question mark in `Who wrote <i>Hamlet</i>?` with the previous Blaze implementation.

A navigation link that holds only an image takes its label from the image's `alt` or `title`, and the entry keeps the image path so that a reader can show it.

**Code:** [nav_labels.h](extensions/nav_labels.h), `_labelImage` in [lvtinydom.h](crengine/include/lvtinydom.h), and [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream.

**Last check.** In [`0d90682d`](https://github.com/koreader/crengine/commit/0d90682de310ca3a6843243a55d5d14c0264b5bc), CREngine uses image alt text for an otherwise empty label, then tries the enclosing element’s title. Blaze also reads the image’s own title, combines image alternatives with text and keeps the image path for image-only entries.

### DTBook chapters in EPUB 2

**Summary:** spine items of type `application/x-dtbook+xml` load as chapters.

**Code:** [dtbook.h](extensions/dtbook.h) and `ImportEpubDocument` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream.

### Authored contents targets

**Summary:** the EPUB parser records whether the table of contents came from the book.

**Blaze:** [`epubfmt.cpp`](crengine/src/epubfmt.cpp) records whether the TOC came from an EPUB 3 contents list or an NCX navigation map. Landmarks, printed page lists and the spine can supply fallback entries. Kobalt uses authored targets to find opening paragraphs. An EPUB file can split prose in the middle of a chapter.

Blaze also records [landmarks](crengine/src/epubfmt.cpp) separately, so a reader can use them even when the book supplies a table of contents.

### Reader defaults for paragraphs

**Summary:** user agent styles can set a paragraph indent and a page break rule that the book's own styles override.

`default-text-indent` sets an indent for unstyled prose that gives way to an indent the book sets on an ancestor. `-cr-avoid-normal-block` asks the page splitter to avoid breaks inside plain blocks as a reader default. The `hr` border width scales with the screen DPI.

**Code:** `DEFAULT_TEXT_INDENT` and `avoid_normal_block` in [cssdef.h](crengine/include/cssdef.h), [lvstsheet.cpp](crengine/src/lvstsheet.cpp) and [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** not upstream.

### Optical size setting

**Summary:** a reader setting can fix the optical size of variable fonts, in points.

Zero follows CSS. Ordinary text and Bold Reading use the same width and optical size.

**Code:** `LVRendSetFontOpticalSize` in [lvrend.h](crengine/include/lvrend.h) and [font_selection.cpp](extensions/font_selection.cpp).

**Upstream:** not upstream. Upstream follows the CSS `font-optical-sizing` property and has no reader setting.

### Script preferences for missing glyphs

Blaze tries Sourcerer for missing Cyrillic clusters before the general Noto Serif chain. The selected face keeps every cluster it can shape. The same preference applies to untagged passages and to quotations in a different language from the book.

Both measurement and drawing end a run of missing glyphs when the next HarfBuzz cluster needs a different fallback. A Greek letter next to a Cyrillic word can then use Noto Serif even if Sourcerer includes that particular Greek glyph. A preferred face with gaps delegates to the ordinary chain. The cache keeps the selected weight, slant and sizing mode.

**Code:** `scriptFallbackFamily`, `LVFreeTypeFace::missingFont`, `measureText` and `DrawTextString` in [lvfntman.cpp](crengine/src/lvfntman.cpp). [Fallback style tests](../../../tests/unit/engine/fallback_styles.cpp) compare adjacent scripts with separately rendered runs.

**Upstream:** Kobalt-specific policy for its bundled faces.

**Last check.** Both engines now finish measuring pending fallback glyphs before deciding that a run exceeds the available width. See [`1243d335`](https://github.com/koreader/crengine/commit/1243d3359bcacb99f8ed1d57e86b67a1d3ff98c3). The choice of Sourcerer for Cyrillic remains specific to Kobalt.

### Reader policy for light font weights

**Summary:** Kobalt renders requests below regular at regular weight when it replaces a publisher font. Publisher Fonts keeps the book's weights for a named font that resolves. A reader preference can also normalize those weights and set a regular minimum for the selected variable weight.

Blaze keeps the original family list across inheritance. Generic family mappings and the fallback stages of the selector use the reader's base weight when the requested publisher weight is below 400. An explicit reading font uses that base weight regardless of family matching. This keeps the chosen variable weight and lets bold and italic resolve independently.

**Code:** `PROP_FONT_LIGHT_WEIGHTS` in [lvdocviewprops.h](crengine/include/lvdocviewprops.h), family inheritance in [lvrend.cpp](crengine/src/lvrend.cpp), and `LVFontSelector::select` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** Kobalt reader policy. The previous synthetic thinning was reproduced in Blaze.

### Synthetic bold for static fonts

**Summary:** a host can set the minimum weight for synthetic bold when it registers a static face.

Kobalt sets this minimum to 700 for its bundled Noto Serif CJK Regular faces. At 600 the added strokes closed gaps in dense characters. Blaze first matches the requested weight against the available faces. Between the design weight and the minimum, it keeps the original outlines and metrics. It retains the requested weight for fallback fonts. The setting does not affect lighter requests or other faces.

**Code:** `RegisterStaticFontFace` and `loadAndCache` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** Kobalt reader policy. Reproduced the extra strokes in Blaze with vertical Chinese text. By inspection, upstream applies synthesis to static faces without a per-face threshold.

### Optionally leave out pages of only margin or padding

**Summary:** when a keep-together group is taller than a page, a margin or bottom padding that does not fit at the bottom of a page can fill the next page alone.

The splitter places the lines of such a group one by one. A line that does not fit flushes the page and starts the next one. A margin between blocks that avoid a break, or the bottom padding of a box, is such a line. When the line after it does not fit below it either, the page holds only that space and shows blank. Its start position is also the start of the page beside it, so a saved position on it opens that page. CSS keeps such a page, and so does Blaze by default. When the host asks with `ldomDocument::setKoblazeDropBlankPages()`, which Kobalt offers as a book normalization rule, Blaze does not add a page whose lines are all margin or padding lines (`RN_LINE_WHITESPACE`), unless one of them shows something (`RN_LINE_VISIBLE_SPACE`): a float or an initial letter runs through it, or the box's background or one of its borders paints its padding. A line without height does not count as content. The next page starts where that space ends, and the page before it can become the last page of its chapter; it keeps the spacing of a full page. This does not depend on the pages before it, so a part of the book laid out alone has the same pages as the whole book. A document of only such space keeps its first page. With the rule on, a blank page made on purpose from padding alone, inside a book, no longer shows. Pages with content stay the same. The switch is part of the render hash, so a cached layout made with the other choice is not reused. Rendering policy version 30 repaginates cached layouts.

Found by reading: `addLinesToPage` and `flushCurrentPage` are the same in the recorded revision, which has no flag for margin and padding lines. Reproduced in Blaze on a short page, with a kicker paragraph with a large bottom margin before a heading that avoids a break before it, and with a box with a large bottom padding ([page layout test](../../../tests/unit/engine/page_layout.cpp)).

**Code:** `ldomDocument::setKoblazeDropBlankPages` in [lvtinydom.h](crengine/include/lvtinydom.h), `PageSplitState2::flushCurrentPage` in [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp), and `koblazeVisiblePadding` and the `Blaze:` comments for `RN_LINE_VISIBLE_SPACE` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** not upstream. The recorded revision keeps such pages and has no switch.

### Optionally make every font size an exact fraction of the default font

**Summary:** a host switch makes every font size a fraction of the default font, kept to 1/256, so that changing the default font scales the whole document exactly. Fixed sizes such as px and pt follow it too.

CSS keeps fixed font sizes fixed, and so does Blaze by default. A book that sets its body text in px or pt then ignores the reader's font size. The root style also gives the default font in whole screen pixels, so each nested em or percent size is rounded down to a pixel: with a 46 px default font, 0.9em inside 0.9em gives 41 px and then 36 px, not 37.26 px. The ratio between the body text and the default font then changes with the default font.

When the host asks with `ldomDocument::setKoblazeRelativeFontSizes()`:

- The root style takes the default font as 1 `urem` instead of screen pixels. Em and percent sizes take the parent's unit, so they stay in `urem` with 1/256 as their precision. A font is still drawn at a whole pixel size, rounded down once.
- `setNodeStyle()` turns px, pt and other fixed font sizes into `urem`, where 16 px is 1 urem and a CSS inch is 6 urem. It turns rem into `urem` through the computed size of the root element (`html` or `DocFragment`), so `html { font-size: 62.5% }` with a rem body keeps working.
- Other lengths, such as margins in px, stay fixed. The switch is part of the render hash only when it is on, so a cached layout made with the other choice is not reused, and existing layouts stay valid without it.

Kobalt uses the switch for its Normalize body text size rule. It measures the size of the book's body text in 256ths of the default font, and picks the default font that draws the body text at the reader's size.

**Code:** `ldomDocument::setKoblazeRelativeFontSizes` and the root style in `ldomDocument::setRenderProps` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), and the font-size `Blaze:` comments in `setNodeStyle` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** not upstream. CREngine supports `urem`, but `setRenderProps` sets the default font size in screen pixels. `setNodeStyle` leaves `px` and `pt` sizes in their original units. There is no switch to make them relative to the default font.

## Bug fixes

### JPEG setup errors return to the decoder

**Summary:** libjpeg can call the error handler during `jpeg_create_decompress`, before it reads any image data.

The handler uses `longjmp`. Upstream sets the recovery point after creating the decompressor. Blaze sets it before creation so a setup error takes the same cleanup path as a read error. The decompressor starts zeroed, so cleanup also works before the source manager exists.

A PocketBook user [reported a crash](https://github.com/nicoverbruggen/kobalt/discussions/333) when the decoder used JPEG v8 headers with a v6b library. We confirmed the call order by reading the code. The header mismatch was specific to the build.

**Code:** `LVJpegImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream at `a459d926` by source inspection.

### Glyph cache items are allocated with 16-byte alignment

**Summary:** `LVFontGlyphCacheItem` requires 16-byte alignment, which `malloc` does not guarantee on 32-bit ARM.

`LVFontGlyphCacheItem::bmp` is declared `alignas(16)`, making `alignof(LVFontGlyphCacheItem) == 16`. Both `LVFontGlyphCacheItem::newItem` overloads allocated the struct with `malloc`, which guarantees only 8-byte alignment on 32-bit ARM Linux targets, making access undefined behavior and risking `SIGBUS` when the compiler emits 16-byte aligned NEON stores. Blaze allocates items with `posix_memalign` (and `_aligned_malloc`/`_aligned_free` on Windows) while keeping `free` in `freeItem` on POSIX.

Found by reading and confirmed with `alignof` and allocation checks in the [engine contract test](../../../tests/unit/engine/engine_contract.cpp); a 32-bit ARM crash was not reproduced on 64-bit macOS, where `malloc` already returns 16-byte aligned pointers.

**Code:** `LVFontGlyphCacheItem` in [lvfntman.h](crengine/include/lvfntman.h).

**Upstream:** present upstream at `a459d926` by source inspection.

### Non-linear sections with nested footnote asides stay in one flow

**Summary:** `STYLE_HAS_CR_HINT(..., NON_LINEAR_COMBINING)` matched plain `CSS_CR_HINT_NON_LINEAR`, splitting `linear="no"` sections containing footnote asides and headings across flow 0 and merging adjacent `linear="no"` spine items.

`CSS_CR_HINT_NON_LINEAR` is `0x00100000` and `CSS_CR_HINT_NON_LINEAR_COMBINING` is `0x00300000` (a two-bit flag that includes `NON_LINEAR`). Because `STYLE_HAS_CR_HINT` tests whether any bit is set, a plain `non-linear` element such as `DocFragment[NonLinear]` started a combining sequence. Nested `<aside epub:type="footnote">` elements then joined that sequence and closed it at the next non-aside sibling (such as a group heading), dropping subsequent content in the `linear="no"` spine item back into flow 0 and also merging adjacent `linear="no"` spine items into one flow. Blaze checks that both bits of `CSS_CR_HINT_NON_LINEAR_COMBINING` are set at the three sites in `renderBlockElementEnhanced`. Rendering policy version 38 repaginates cached layouts.

Reproduced in Blaze with a synthetic EPUB whose `linear="no"` spine item contains groups of footnote asides under headings, in the [chapter parity test](../../../tests/unit/engine/chapter_parity.cpp).

**Code:** `renderBlockElementEnhanced` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream at `a459d926` by source inspection.

### Reopening a large cached book no longer overwrites saved style chunks

**Summary:** `tinyNodeCollection::loadNodeData` wrote to `_styleStorage` before `_styleStorage.load()`, overwriting saved style chunks in the cache file when the document exceeded the style storage memory limit.

During `ldomDocument::loadCacheFileContent`, `loadNodeData` runs before `_styleStorage.load()` and called `setNodeFontIndex(..., 0)` for every element. That allocated zeroed style chunks that `_styleStorage.load()` later replaced; however, once the document exceeded `1.1 * STYLE_CACHE_UNPACKED_SPACE * factor`, `ldomDataStorageManager::compact` swapped those zeroed chunks into the open cache file over the saved style chunks. `checkRenderContext` then found missing root styles and forced a complete re-layout on every open. Blaze removes the early `setNodeFontIndex` call because `updateLoadedStyles` initializes every element's font index after `_styleStorage.load()`.

Reproduced in Blaze with a 40,000-element EPUB under a reduced storage factor (`0.1`) in the [large-book storage test](../../../tests/unit/engine/large_book_storage.cpp): warm reopen dropped from 125 ms (with `style is not set for root node` and a full re-layout) to 6 ms with the cached layout reused.

**Code:** `tinyNodeCollection::loadNodeData` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream at `a459d926` by source inspection.

### Invisible colors bleed into scaled illustrations

Blaze decoders supply straight RGB and inverted alpha. Averaging the channels independently lets the color of transparent pixels change adjacent strokes. The [image cache check](../../../tests/unit/engine/image_decode_cache.cpp) reproduced a color difference when only the fully transparent background changed.

The full-image and streamed filters now average premultiplied colors and opacity, then return straight colors with inverted alpha for drawing. The full-image filter consumes its caller’s disposable decode buffer. The streamed path converts each row before filtering, including on NEON. The scalar filter uses unsigned weights and sums because an opaque channel can reach 255 times 2²⁴. UBSan reproduced signed overflow at half size.

**Code:** `qSmoothScaleImage` and `SmoothRowScaler` in [qimagescale.cpp](crengine/qimagescale/qimagescale.cpp).

**Upstream:** present by inspection. The recorded revision averages the straight channels in the full-image scaler and uses signed sums in its scalar filter. The streamed path is specific to Blaze.

### Alpha blending rounds by 255 instead of truncating by 256

**Summary:** blending a translucent color over an identical background (such as `rgba(255,255,255,0.6)` over white) produced 254 instead of 255.

`ApplyAlphaRGB` and `ApplyAlphaGray8` shifted the weighted sum right by 8 bits (`>> 8`), dividing by 256 even though `alpha + (alpha ^ 0xFF) == 255`. Blending any non-zero channel over itself therefore dropped by 1, turning translucent white boxes over white paper into visible near-white bands on e-ink panels. Blaze rounds by 255 with `DIV255` in both helpers.

Reproduced in Blaze with an EPUB paragraph styled with `background-color: rgba(255,255,255,0.6)` over white paper in the [page layout test](../../../tests/unit/engine/page_layout.cpp), where rendered pixels changed from `(254,254,254)` to `(255,255,255)`.

**Code:** `ApplyAlphaRGB` and `ApplyAlphaGray8` in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp).

**Upstream:** present upstream at `a459d926` by source inspection.

### Strict hit testing rejects text down a vertical column

Vertical text lines store the column thickness in `width` and the end of the formatted text in `inline_end`. The point lookup used `width` as the limit for both writing modes, so a press farther down the column could miss the text. Blaze uses the formatted inline extent for vertical lines.

Document boxes retain widths from horizontal layout. A strict lookup can miss them before checking the line, including when a paragraph inset makes its box narrower than the page. Blaze retries by column offset when exact lookup finds no final block. It checks that the point is within the vertical block's column span and after its inline start before checking the formatted text.

Reproduced with a vertical Japanese EPUB. Presses on glyphs beyond the column thickness and beyond the horizontal page width both missed.

**Code:** `ldomDocument::createXPointer` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** the bounds check at `a459d926` uses the line width. Its horizontal formatter uses that field for the inline extent.

### Copying and growing DOM name tables can access invalid memory

Clearing a name table frees its entries. The copy constructor then scans the full name-index capacity, which can contain freed entries, and clones each live entry separately for its two indexes. Blaze clones only the live entries and shares each copy between the indexes.

Adding names or loading a larger cached table used `realloc` on arrays allocated by `new[]`. Growing near the end of the 16-bit ID range also wrapped the array capacity. Blaze allocates replacement arrays with the same allocator and uses a wider capacity. The existing `IMAP` cache format and its accepted ID range stay the same.

AddressSanitizer reported use after free after clearing and copying a table, an allocation mismatch on ordinary growth, and a bus error when adding ID 65521. The [document cache test](../../../tests/unit/engine/document_cache.cpp) checks copy ownership, growth and cache loading.

**Code:** `LDOMNameIdMap` in [lstridmap.cpp](crengine/src/lstridmap.cpp).

**Upstream:** reproduced all three failures against `a459d926`.

### A forward seek in a deflated ZIP member reads outside its buffer

**Summary:** `LVZipDecodeStream::Seek` leaves the position after the decoded bytes, and the next read copies a negative length.

For a target after the decoded bytes, `Seek` asked `skip()` for the distance from `total_out`. `skip()` counts from the start of the output buffer, which `total_out` already includes, so it stopped one buffer early. Blaze passes the distance from the start of the buffer.

Reproduced in Blaze through the engine's archive stream: read 10 bytes of a 40,000-byte member, seek to byte 16,394, read again. AddressSanitizer reported `negative-size-param: (size=-15)` in `LVZipDecodeStream::Read`, and an ordinary build crashed. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) seeks to three such positions. Kobalt reads books through its own ZIP reader, so no reader path uses this stream.

**Code:** `LVZipDecodeStream::Seek` in [lvstream.cpp](crengine/src/lvstream.cpp).

**Upstream:** the same call is present at `a459d926` by source inspection.

**Last check.** CREngine corrected forward seeks in deflated ZIP members in [`de106a17`](https://github.com/koreader/crengine/commit/de106a17163bdc566f53029ff2defc414c646e49).

### An empty MathML script element crashes the width measurement

**Summary:** `<msup/>`, `<msub></msub>` and other script elements without children read the first cell of an empty table.

`MathML_fixupTableLayoutForRenderedWidths` reorders the measured cells of a script element and starts with `table[0][0]`. An element without children has no row or no cell. Blaze returns early for such a table. Scripts nested past Blaze's element depth limit reach the same code, because the innermost one is left empty.

Reproduced in Blaze: `<math><msup/></math>` in a chapter crashed while the book was laid out. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) lays out six such elements and 40 nested scripts.

**Code:** `MathML_fixupTableLayoutForRenderedWidths` in [mathml_table_ext.h](crengine/src/mathml_table_ext.h).

**Upstream:** the same access is present at `a459d926` by source inspection.

### Scripts over and under an operator without italic correction

**Summary:** a font can omit the italic correction for a MathML operator. Blaze keeps the default zero shift if the metric lookup fails.

**Code:** [mathml_table_ext.h](crengine/src/mathml_table_ext.h). The [MathML test](../../../tests/unit/engine/mathml.cpp) lays out operators with scripts.

**Upstream:** at `a459d926` the operator branch reads the result even when the lookup leaves it unset.

### An empty MathML string quote never finishes parsing

**Summary:** `<ms lquote="">` replaces the empty string in a loop that has no end.

`getMathMLAdjustedText` escapes the quote characters inside an `<ms>` string with `while ( mtext.replace( lquote, … ) )`. An empty quote is valid MathML, and the empty string is found at position 0 every time. The chapter never finished parsing and the string kept growing. Blaze scans the original text once and escapes each nonempty quote where it occurs. This preserves the right quote and avoids searching the replacement text for a temporary character. Upstream uses the left quote for both sides and uses U+FFFF as a temporary character. We found the temporary character issue by reading the code.

Reproduced in Blaze: opening a chapter with `<ms lquote="">text</ms>` was still running after 10 seconds. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) opens three such strings.

**Code:** `MathMLHelper::getMathMLAdjustedText` in [mathml.cpp](crengine/src/mathml.cpp).

**Upstream:** the same loops are present at `a459d926` by source inspection.

**Last check.** CREngine handles empty quotes and escapes the right quote correctly in [`eb9a1a20`](https://github.com/koreader/crengine/commit/eb9a1a20f91869f34cebd5c1cb89789b1ff0ef97). Blaze still uses a single pass without temporary replacement characters.

### A zero intrinsic image dimension cannot supply an aspect ratio

An SVG dimension can round to zero in the raster viewport. `getStyledImageSize` divided by that dimension when deriving an automatic size. Blaze returns zero for a side whose ratio has a zero base, in the SVG sizing and in the CSS sizing rules. Explicit dimensions and constraints still apply.

Reproduced in Blaze with integer checks enabled: an SVG with `width='0.4'` in an `img` with `width:100px` divided by zero. The [image proportions test](../../../tests/unit/engine/image_proportions.cpp) lays out such an SVG with a thin width and with a thin height.

The same test reproduced a division by zero in `drawBackgroundImage` with `background-size:contain`. Blaze skips a background whose raster image has no pixels before it calculates the scale.

An explicit zero in `background-size` also suppresses the background. At `a459d926` the sizing code treats zero as `auto`. Before the fix a 40 × 40 PNG with `background-size:0px auto` still painted at its full size.

**Code:** `imageSideFromRatio` and `getStyledImageSize` in [lvrend.cpp](crengine/src/lvrend.cpp), and `drawBackgroundImage` in [drawutil.cpp](crengine/src/drawutil.cpp).

**Upstream:** the same divisions are present at `a459d926` by source inspection.

### Obfuscated fonts fail when the identifier contains whitespace

**Summary:** the IDPF font obfuscation key keeps whitespace inside the unique identifier, so the embedded fonts do not load.

The [EPUB 3.3 obfuscation key](https://www.w3.org/TR/epub-33/#sec-resource-obfuscation-key) is the SHA-1 of the unique identifier after all XML whitespace (U+0020, U+0009, U+000D and U+000A) is removed. Upstream calls `trim()`, which removes only spaces and tabs at the two ends. The XML parser already turns a line break into a space, so an identifier on a line of its own still works. An identifier with a line break or a space inside it gives a wrong key. Blaze removes all four characters everywhere in the identifier.

Reproduced in stock KOReader: a minimal EPUB showed plain letters and logged a font load error. With only the line break removed, the same font bytes drew the font's test glyphs. Kobalt's regression is `checkObfuscatedFonts` in [tests/unit/engine/reader.cpp](../../../tests/unit/engine/reader.cpp), which uses the identifier `" test-\tiden\n tifier\r "`.

**Code:** `setIdpfManglingKey` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** present upstream.

### Obfuscated fonts with an encoded name do not load

**Summary:** a font name with a space or another encoded character is not found in `encryption.xml`, so the font is read without removing the obfuscation.

The `URI` of a `CipherReference` is percent-encoded, such as `my%20font.ttf`. The archive has `my font.ttf`. Upstream decodes the links in the package file but keeps this one as written, so the two names do not match. Blaze decodes both.

Reproduced in Blaze: the page showed the fallback font. The regression is `checkObfuscatedFonts` in [tests/unit/engine/reader.cpp](../../../tests/unit/engine/reader.cpp).

**Code:** `EncCallback::OnAttribute` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** present upstream.

### EPUB head stylesheets can hide text on screen

**Summary:** Blaze applies each linked or embedded stylesheet in source order when its media conditions match.

Upstream puts linked stylesheets before embedded stylesheets and joins the contents of all `style` elements. This changes which rule wins at equal specificity. A rule in one element also makes a leading `@import` in the next element appear too late. The importer drops the `media` attribute of `style`, so a rule for print can hide a paragraph on screen.

Blaze keeps the first unconditional link on the fragment when it comes first. Each remaining sheet gets its own `stylesheet` child. Blaze checks the media condition before parsing each sheet, including its imports, and shares the same cascade across the fragment. It reads past conditions on a rejected media type to check the next alternative.

**Code:** `ldomDocumentFragmentWriter` in [lvtinydom.h](crengine/include/lvtinydom.h), `forEachHeadSheet` and `applyNodeStylesheet` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), and `LVMatchesMedia` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** present upstream. We checked the pinned revision and saw all three failures in Kobalt with small EPUBs.

### Repeated chapters and relative links in EPUB

**Summary:** A link to a repeated chapter goes to the first occurrence. A fragment within the current chapter stays there.

The [importer](crengine/src/epubfmt.cpp) registers aliases first, then writes direct destinations in reverse spine order. Direct paths take precedence over aliases, and the first occurrence of a repeated path wins. Each spine position keeps its own destination. [LVCombineEpubPaths](crengine/src/lvstream.cpp) stops parent segments at the archive root. A decoded chapter directory such as `Issue#1` is part of the archive path. Only the relative reference can start a query or fragment. The general path resolver for other formats stays unchanged.

**Upstream:** present upstream. The pinned writer replaces earlier path mappings. The repeated chapter and monastery image fixtures reproduced the problems in Kobalt.

### Package language and metadata direction

**Summary:** The package language does not set the language of untagged XHTML. The package direction supplies a default for titles and creators.

[TextLangMan](crengine/src/textlang.cpp) selects a neutral language for untagged text and keeps the package dictionary as a fallback. The [CSS parser](crengine/src/lvstsheet.cpp) matches `:lang()` against the inherited content language. The [EPUB importer](crengine/src/epubfmt.cpp) keeps metadata direction separate from page progression. A field can override the package direction or request automatic direction.

Blaze stores the spine’s `page-progression-direction` in the document properties. The [reader](adapter/column_view.h) can use it independently of the direction of metadata and the writing mode of the text.

**Upstream:** present upstream. The pinned language lookup returns the main language for untagged text. The importer keeps title and creator text without direction. We checked both paths in the source.

### Styles in inline SVG

**Summary:** Embedded CSS can paint an SVG pattern. The surrounding XHTML can style inline shapes.

The [XML parser](crengine/src/lvxml.cpp) consumes SVG CDATA delimiters before the DOM stores the stylesheet. Otherwise escaped delimiters invalidate its first selector. The [stylesheet parser](crengine/src/lvstsheet.cpp) and [SVG serializer](crengine/src/lvtinydom.cpp) preserve fill, stroke and stroke width from the enclosing document. A separate SVG file keeps its own style.

**Upstream:** present upstream. We checked the pinned parser and serializer and reproduced the black pattern in the W3C books.

### External SVG files resolve their own references wrongly

**Summary:** an SVG file referenced from XHTML looks up its images relative to the XHTML file, not to itself.

`lunasvgGetImageSource` resolves through `doc->getObjectImageSource(url, node)`, which is relative to the node's document. An SVG in another folder then shows a blank area where its image should be, or, when a file of the same name exists in the wrong place, the wrong image. For an external SVG file, Blaze resolves the reference against the folder of the SVG file. Inline SVG and data URLs keep the document lookup.

Reproduced in stock KOReader with two control EPUBs. In the first, the image area stayed blank, while the same PNG embedded in the SVG drew correctly. In the second, images with the same name in several folders showed that KOReader can silently draw the one at the package root. Kobalt checks the colors of an SVG-relative PNG in [tests/unit/engine/reader.cpp](../../../tests/unit/engine/reader.cpp) and the size of an external SVG image in [tests/unit/engine/image_proportions.cpp](../../../tests/unit/engine/image_proportions.cpp).

**Code:** the `Blaze:` comment near `lunasvgGetImageSource` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### A prefixed closing tag can stall chapter opening

**Summary:** the parser can keep reading the same characters when a closing style or script tag crosses the input buffer boundary.

The parser waited for ten characters. A name with a namespace prefix can need more. With ten characters left before the end of the buffer, the parser could neither recognize the closing tag nor refill the buffer. Blaze asks for the length of the qualified name plus the delimiters. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) splits both closing tags at this position and searches for the next paragraph.

**Code:** `LVXMLParser::ReadText` in [lvxml.cpp](crengine/src/lvxml.cpp).

The refill also stopped with more than 512 unread characters, even when the closing tag needed more. Blaze moves the unread prefix to the start of the buffer and reads until the tag fits or the buffer stops growing. The test also splits a closing tag with 513 characters left.

If the closing tag exceeds the entire 4,096-character buffer, Blaze uses the normal XML parser for that element. It reads names across refills. The test verifies that the next paragraph survives in this case too.

**Upstream:** the fixed lookahead, the 512-character refill limit and the single-buffer match are present at `a459d926` by source inspection.

### UTF-16 separates supplementary characters into two values

The UTF-16 decoders pass each 16-bit unit to the document as a separate Unicode value. Blaze combines a high and low surrogate into one code point in either byte order. If a buffer ends between the units, the decoder waits for the remaining bytes, including when a stream returns a short read. A byte-limited read leaves an incomplete pair for the next read. Seeking now fills the buffer with the bytes actually read before decoding the requested range.

Reproduced through EPUB import and document search. The UTF-8 edition found the same text that the UTF-16 editions missed. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) checks search in both UTF-16 byte orders. Document cache format version 21 refreshes already parsed books.

**Code:** `LVTextFileBase::ReadChars`, `LVTextFileBase::fillCharBuffer` and `LVFileParserBase::Seek` in [lvxml.cpp](crengine/src/lvxml.cpp).

**Upstream:** the same separate-unit decoding and seek buffer-length assumption are present at `a459d926` by source inspection.

### A tab or a quoted greater-than sign drops XML attributes

**Summary:** an image can disappear when a tab separates its name from its attributes or when its alt text contains `>` before the source attribute.

Blaze accepts the same whitespace after a name as between attributes. It reads a quoted value up to the matching quote. HTML permits both angle brackets inside quotes. In XML a raw `<` lets the parser recover from a missing quote. Recovery consumes only `<` so it keeps the next tag name or closing slash.

**Code:** `LVXMLParser::ReadIdent` and `LVXMLParser::Parse` in [lvxml.cpp](crengine/src/lvxml.cpp).

**Upstream:** present upstream by source inspection at `a459d926`.

**Last check.** CREngine preserves quoted `>` characters in [`fc33bc65`](https://github.com/koreader/crengine/commit/fc33bc6569f2c5bf0afffd1fc819ca3b6f08d9d0). Its identifier parser still omits tabs from the list of separators.

### Western European text can contain Cyrillic letters

**Summary:** the Windows-1252 table uses Windows-1251 values for part of the range from 0x80 through 0x9F. For example, `œ` becomes `њ`.

Blaze uses the Windows-1252 characters and keeps unassigned bytes as C1 controls. The decoder also uses this table for its Latin-1 aliases.

**Code:** `__cp1252` in [crtxtenc.cpp](crengine/src/crtxtenc.cpp).

**Upstream:** present upstream by source inspection at `a459d926`.

### CMYK JPEGs do not appear

**Summary:** libjpeg cannot decode a CMYK or YCCK image directly to BGRX.

Blaze requests CMYK rows and converts them in place to opaque pixels. It treats the Adobe marker as a signal that the ink values are inverted. The conversion uses the black channel but does not apply an ICC color profile.

**Code:** [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream by source inspection at `a459d926`.

### Norwegian language tags select English hyphenation

**Summary:** the dictionary lookup recognizes `no` but misses Bokmål and Nynorsk.

Blaze maps `nb`, `nn` and their regional forms to the Norwegian patterns. It also recognizes the three-letter Norwegian, French and German codes for dictionary selection. Shaping still receives the original language tag.

**Code:** `TextLangMan::getHyphMethodForLang` in [textlang.cpp](crengine/src/textlang.cpp).

**Upstream:** present upstream by source inspection at `a459d926`.

### Short and offset interlaced GIF frames lose rows

**Summary:** the GIF decoder can emit a row outside the screen or emit the same row twice.

`LVGifFrame::Draw` advances through interlace passes as it emits screen rows. A pass whose first row is outside the frame still gets used, and frame offsets do not affect the emitted row index. Blaze walks the four passes over frame rows, skips empty passes, and adds the frame's top offset. Rows outside the frame are filled with the background.

Reproduced with a bounded receiver on Blaze's inherited decoder. A 4 × 3 frame emitted rows 0, 4 and 2. An offset frame in a 4 × 5 screen emitted row 1 twice and missed row 3. The fixtures in [tests/unit/engine/epub_compatibility.cpp](../../../tests/unit/engine/epub_compatibility.cpp) check that every row arrives once and has the expected pixels.

When the frame has a local palette, only its pixels use that palette. The surrounding screen takes its background from the global palette. An offset frame with a different local color at the background index reproduced the wrong color in the surrounding rows. Blaze also keeps a two-color local table at its declared size. Both palette mistakes are present at `a459d926` by source inspection.

**Code:** `LVGifFrame::Draw` and `LVGifFrame::DecodeFromBuffer` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** the same loop is present at `a459d926` by source inspection.

### A line with only a hyphen can repeat forever

**Summary:** some languages repeat a hyphen at the start of the next line. If only the hyphen fits, the formatter can keep starting at the same character.

Forbidding a normal break at the repeated hyphen does not prevent a forced break there. Blaze repeats the hyphen only if the line also held another character. The [page layout test](../../../tests/unit/engine/page_layout.cpp) uses a first-line indent that leaves room for just the hyphen. The rest of the paragraph has the full width, so the extra hyphen was visible on the second line.

**Code:** [lvtextfm.cpp](crengine/src/lvtextfm.cpp) and [lvtextfm_vert.cpp](extensions/vertical/lvtextfm_vert.cpp).

**Upstream:** the horizontal formatter at `a459d926` also backs up over a lone hyphen. The vertical formatter is local.

### Oversized keep-together groups can leave widows and orphans

**Summary:** when a paragraph with `break-inside: avoid` spans pages, the fallback can isolate its first or last line even when the protected lines would fit together.

The renderer records the boundaries protected by `widows` and `orphans` separately from general keep-together rules. When the page splitter has to break a group, it can move the protected lines together to a fresh page when they fit there.

Reproduced in Blaze with a [synthetic EPUB](../../../tests/unit/engine/advanced_text.cpp). Forcing hyphenation changed the wrapping so the last page held just one line. The fallback now moves the last two lines together, and the same protection keeps the first two lines together after a filler paragraph.

**Code:** [lvrend.cpp](crengine/src/lvrend.cpp) and `PageSplitState2::addLinesToPage` in [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp).

**Upstream:** the same fallback is present at `a459d926` by source inspection.

### A line of text taller than the page is cut across two pages

**Summary:** line spacing can make a line of text taller than the page, and the page splitter then cuts it in two.

At 300% line spacing and a large text size on a short page, the height of a line, with its leading, is more than the page height. The page splitter slices such a line: the top of its text ends one page and the bottom starts the next. Blaze takes the excess out of the leading above and below the text when a line is finished, half from each side and never more than the leading, so the line fits on one page and its text keeps its size. Lines with images or inline boxes keep their height. An outside list marker is formatted with the page height of the text too, not the screen height, so that it loses the same leading and stays on the baseline of its item. Pages whose lines fit stay the same. Rendering policy version 30 repaginates cached layouts.

Found by reading: the recorded revision computes the line height the same way and slices lines taller than a page in `addLinesToPage`. Reproduced in Blaze with 300% line spacing on a page shorter than one line ([page layout test](../../../tests/unit/engine/page_layout.cpp)).

**Code:** `addLineHorizontal` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), and the list marker in `DrawDocument` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present in the recorded revision.

### A space can get a line of its own after an emergency line break

**Summary:** when a line is narrower than one letter, the space between two words can get a line, and a page, of its own.

When no break opportunity fits on a line and not even its first letter fits, the formatter breaks after that letter. A space right after it starts the next line. If the letter after the space does not fit beside it either, the space is the whole line: the line shows nothing, and at a large text size it fills a page that has no position of its own. Blaze puts a collapsible space that allows a break after it on the line before, as a break at that space would, so it is not drawn at the start of a line. Spaces kept as written (`pre`, `pre-wrap`) and spaces in `nowrap` text stay where they are. Lines that break at a normal break opportunity are not affected. Rendering policy version 30 repaginates cached layouts.

Found by reading: the emergency break in `processParagraphHorizontal` is the same in the recorded revision. Reproduced in Blaze with a bold heading at a large text size in a box with side padding, so that a line is narrower than one letter ([page layout test](../../../tests/unit/engine/page_layout.cpp)).

**Code:** `processParagraphHorizontal` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present in the recorded revision.

### Page breaks inside a multi-page inline box

**Summary:** when a table or poem uses `display: inline-block` and spans pages, its first lines on the next page can also appear at the bottom of the previous page.

The inline box painter widens the clip to allow glyphs with negative margins to extend outside their line. Blaze keeps the clip at each page edge that cuts the line and passes that limit to descendants during the draw. A box that fits can still paint its overhang. The clip affects painting only.

Reproduced in stock KOReader v2026.07.1 with an EPUB containing a table inside an inline block. A row printed once in the book appeared on both pages. Changing the wrapper to `display: block` removed the repetition. The [synthetic table fixture in `inlineBoxAcrossPages`](../../../tests/unit/engine/page_layout.cpp) builds twelve numbered rows and compares their painted pixels across several pages with the same table on one tall page.

Clipping alone can split a glyph across two pages. The recorded upstream formatter discards the inline box’s measured lines, and the page splitter slices an oversized line at the page height. Verified by reading the pinned source. Blaze retains the measured line ends and break flags for oversized horizontal inline boxes with a single flow and no footnote links. When the box is alone on a line, pagination uses those breaks. A box without usable internal lines keeps the original slicing behavior.

Upstream tables collect single-column cell breaks only when the outer context requests lines. Inline boxes use a context that collects footnote IDs, so a table in an inline box loses its breaks. Blaze collects table lines when measuring horizontal inline boxes. Rows and inline boxes with footnote links keep the existing pagination. Kobalt turns off footnote link collection while page notes are off.

Reproduced in Blaze with the [long verse test](../../../tests/unit/engine/page_layout.cpp). The final verse disappeared from a 36,000 px inline block because its baseline wrapped to a negative number. At 72,000 px the line height also wrapped. The recorded upstream formatter uses a signed 16-bit baseline and 16-bit heights. Blaze limits the stored baseline to 32,767 px and uses the full height of the box when sizing the line. The cached element record keeps its existing fields.

When such a box fills a line by itself, Blaze places it directly. Delaying placement for `vertical-align: top` or `bottom` would put the distance below the baseline in a signed 16-bit field. The same test checks both alignments.

**Code:** inline box measurement and painting in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), source and line heights in [lvtextfm.h](crengine/include/lvtextfm.h) and line registration in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream.

### Staggered lines in a tall table row split across pages

**Summary:** a one-pixel difference in top padding can make the line boxes of two cells overlap for the entire row. The page splitter then cuts through letters at the bottom of the page.

Blaze looks for breaks that clear every cell in a horizontal row taller than the page. It accounts for vertical alignment and sorts the line boxes by start and then end. The small struct avoids a swap of integer pairs that the Kobo Qt 5 SDK cannot compile. A break can use the leading below the text once it clears the font bounds of every word. The top of the line stays with its text so bookmarks find the right page. Images and inline boxes keep their full line height.

If a stretch still exceeds a page, Blaze starts every cell at the top of the row, because the lines of centered cells seldom line up. Centered is the default for table cells. If that is not enough, it tries aligning the text cells with the tallest cell. A shorter cell can start at the same baseline or one line lower. The shift must fit in the spare height of the cell and cannot exceed one em. Blaze uses the adjustment only if every stretch then fits. Otherwise the cells stay at the top of the row, with the available breaks. A box with another writing mode inside a cell moves down to the next spot between the lines of the other cells, so that it stays on one page. This works while the box fits in its column, leaves one line of the page free, and its cell has spare height. Rows crossed by a rowspan and rows with footnote links keep the existing pagination.

Reproduced in Blaze with differently sized headings and with a one-pixel offset between columns. The [page layout test](../../../tests/unit/engine/page_layout.cpp) also covers a half-line offset. Centered cells are covered by the [mixed writing pages](../../../tests/fixtures/mixed-writing/cases).

**Code:** `addTallRowBreaks` in [lvrend.cpp](crengine/src/lvrend.cpp) and `lvtextLineFontBounds` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** verified by reading `a459d926`. `CCRTable::renderCells` registers each multi-column row as one line. `PageSplitState2::addLinesToPage` slices an oversized line at page height.

### A position in a block with a border or padding opens the page before

**Summary:** the place of a character leaves out the border and padding of its block. When such a block continues on a new page, its first line there seems to be on the page before.

`ldomXPointer::getRect()` added the border and padding only with `extended`, and most callers look up a page without it. A saved reading position, search result or link to the first line of a page then opened the page before. The place now always includes them. Nothing in Blaze or Kobalt corrected for the difference.

Reproduced with synthetic pages in horizontal and vertical text. The [mixed writing pages](../../../tests/fixtures/mixed-writing/cases) cover both.

**Code:** `ldomXPointer::getBoxRect` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### A negative margin removes a forced page break

**Summary:** a heading with `page-break-before: always` and a negative top margin stays on the page before it.

When negative margins are allowed in the main flow and the collapsed margin is below zero, `FlowState::pushVerticalMargin()` moves back and adds an empty line that avoids a break on both sides. It did this before it looked at the pending break, so the break was lost. The start of each spine item has such a break, so a chapter whose first heading has a negative top margin started below the end of the chapter before it. With a forced break pending, Blaze now takes the margin as zero. Rendering policy version 49 repaginates cached layouts.

Reproduced in Blaze with chapters that start with such a heading and with a heading in the middle of a chapter ([chapter slices test](../../../tests/unit/engine/chapter_slices.cpp)).

**Code:** `FlowState::pushVerticalMargin` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present in `4ce1aed1`, the revision that Blaze started from.

### A page of a tall table row has no position of its own

**Summary:** the position of a page is the first text along its left edge. In a table row or flex box taller than a page, that is the first cell, which can end on an earlier page. Every later page of the row then gets a position on that earlier page.

A saved reading position in such a row reopened up to five pages back. When the normal scan finds nothing on the page, Blaze looks for text over the whole width of the page. Other pages do not take this path.

Reproduced with the license box of a Wikisource book and a [synthetic page](../../../tests/fixtures/mixed-writing/cases/horizontal-chapter-tall-row-short-cells.xhtml).

**Code:** `koblazeTextInCells` in [lvdocview.cpp](crengine/src/lvdocview.cpp).

**Upstream:** present upstream.

### The last line of a page in a tall table row cannot be tapped

**Summary:** a page break in the leading below the text leaves the bottom of the line box on the next page. `docToWindowPoint()` rejects that corner, so the line had no word, highlight or selection handle.

Kobalt ends such a line box at the end of its page, in each column of a two-column view. Reproduced with [synthetic pages](../../../tests/fixtures/mixed-writing/cases/horizontal-chapter-tall-row-vertical-block.xhtml).

**Code:** `lineBottomOnPage` in [reader_text.cpp](adapter/reader_text.cpp).

**Upstream:** not upstream. The breaks in the leading are a Blaze change.

### A first-line indent pushes a floated image over the text

**Summary:** A left float reserves space for the illustration, but a paragraph indent moves the image to the right. The first letters of each line beside it can disappear.

Blaze stores the indent on the paragraph. Clearing it on the image fragment alone leaves the paragraph indent in effect. After collecting the fragments of a horizontal float, Blaze clears the paragraph indent when the only content is an image and any surrounding whitespace collapses. This also covers a floated paragraph with a span around the image. Floats with text keep their indent.

Reproduced in Blaze with both forms in two EPUBs and covered by the [image proportions test](../../../tests/unit/engine/image_proportions.cpp).

**Code:** `ldomNode::renderFinalBlock` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** By inspection at the recorded revision, upstream reads the first fragment’s indent and clears it for a directly floated image. It retains the indent for an inline image inside a floated paragraph.

### An inherited odd-pixel text-indent becomes hanging

**Summary:** an inherited `text-indent` with an odd pixel value can turn into a hanging indent.

Upstream stores the `hanging` keyword in bit 0 of `text_indent.value` and tests `value & 1`. That works for parsed values, which are stored × 256. But when a block inherits an `em`, `ex`, `ch` or `%` indent, `inheritLength` turns it into plain pixels of type `css_val_screen_px`, and then every odd pixel count reads as hanging. For example, `<div style="font-size: 21px; text-indent: 1em"><div>…</div></div>` gives the inner block a 21 px indent on every line but the first. Publisher CSS that sets `text-indent` on a container of paragraphs does this. Blaze gives hanging indents their own length type, `css_val_screen_px_hanging`, and passes the flag separately to the formatter.

Reproduced with that example: with upstream's bit test, the first line started at x = 0 and the second at x = 21; with Blaze's change, at 21 and 0.

**Code:** `setNodeStyle` and `renderFinalBlock` in [lvrend.cpp](crengine/src/lvrend.cpp), `css_val_screen_px_hanging` in [cssdef.h](crengine/include/cssdef.h), and the indent setup in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

**Last check.** In [`b04e9760`](https://github.com/koreader/crengine/commit/b04e9760a405561183ddbe6afb89889501801cbd), CREngine clears the low bit after conversion. This avoids an accidental hanging indent but rounds 21 pixels down to 20. Blaze keeps all 21 pixels.

### Use after free when parsing fails

**Summary:** `LVParseXMLStream` and `LVParseHTMLStream` delete the document while its writer still uses it.

Both functions create `ldomDocumentWriter writer(doc)` on the stack. When `CheckFormat()` or `Parse()` fails, they `delete doc`. The writer is destroyed after that, at the end of the scope, and `~ldomDocumentWriter` reads `_document->isDefStyleSet()`. The EPUB importer uses `LVParseXMLStream` for `container.xml`, the OPF, the NCX and the navigation document, so a damaged EPUB can reach this. Blaze deletes the document after the writer is gone, through a small guard object declared before the writer. A simpler upstream fix is to delete the document after the writer's scope ends.

Reproduced: `LVParseXMLStream` on a stream that is not XML gives a heap-use-after-free report in `~ldomDocumentWriter`.

**Code:** `KoblazeStoppedDocument`, `LVParseXMLStream` and `LVParseHTMLStream` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

**Last check.** CREngine also corrected the writer lifetime in both parsing functions in [`46925280`](https://github.com/koreader/crengine/commit/46925280ca21e9e00d318404394ef6ee787aed4b).

### PNG decoding leaks the bitmap on error

**Summary:** a corrupt PNG leaks the whole decoded bitmap.

`LVPngImageSource::Decode` allocates `storage` for all rows, then calls `png_read_image`. A libpng error, or a short read in `lvpng_read_func`, jumps back to the `setjmp` handler, which destroys the read struct but does not free `storage`. A truncated PNG is enough, and every failed decode leaks again. Blaze keeps the pointer in a `volatile` variable and frees it in the handler.

Reproduced: decoding a 512 × 512 PNG cut in half leaked about 1 MB on each attempt.

**Code:** `LVPngImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### A document cache reports success after a short header write

`CacheFile::writeIndex` discards the result of its final header write and clears the pending index update. `flush` then clears the dirty flag and reports success. If the header still points to an old index, the next reader can see a clean file with missing or stale blocks. The opposite transition has a related failure. `write` can change a block after the write that should have marked its file dirty fails. Blaze checks each header write and keeps the pending state so the same save can retry.

Reproduced with a stream that shortens one header write. The save reported success even though the header still had no index, or the write changed a block while the file was still marked clean. A partial header write or a failed sync can leave the file marked clean even if the save returns failure. The next mutation now marks the file dirty again before changing a block. Reopening an empty cache also restores its clean flag before its first write. The tests retry each failed write and reopen the correct block data.

Reproduced a second failure by partially overwriting a block and then retrying its original bytes. The old size and hash still matched the retry, so the cache skipped the write and reopened with a checksum error. A short write of the padding after the block could also report success. Blaze requires a complete rewrite after a failed block write and keeps the cache dirty while a block still needs a retry.

Growing a data block can also free a sector that the index writer then takes for itself. If the index snapshot was taken before that allocation, reopening still lists the sector as free. A later write can overwrite it. Reproduced by growing a block, saving, reopening, and adding a new block. Blaze reserves the index location before taking the snapshot and rejects older snapshots that disagree with the header.

The parsed cache uses `LVBlockWriteStream`. Its flush and eviction paths discarded a block after a failed write, so a later retry lost the bytes. Its final flush also ignored errors from the underlying stream. Reproduced with failed writes, short writes that returned success, and a failed sync. Blaze keeps the dirty block until its complete write succeeds and returns seek, write, and sync errors to the cache. An injected file sync failure also confirmed that automatic sync dropped the error. It now reports the failure to the writer, and the retry attempts the sync again. Appending a zero byte exactly at the end of a cached block also failed to grow the file. The regression flushes and reads back that byte.

The [document cache test](../../../tests/unit/engine/document_cache.cpp) runs these cases through `ldomDocCache::koblazeCacheWriteFailureChecks` and through a stream that fails on request.

**Code:** `CacheFile::setDirtyFlag`, `CacheFile::write`, `CacheFile::writeIndex`, `CacheFile::readIndex` and `CacheFile::flush` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp). `LVBlockWriteStream` and `LVFileStream::Flush` in [lvstream.cpp](crengine/src/lvstream.cpp), `LVNamedStream::handleAutoSync` in [lvstream.h](crengine/include/lvstream.h).

**Upstream:** present upstream.

### The style fingerprint misses the final element at a node-part boundary

The element count stores the highest allocated slot. The style scan rounded that index up to a part count, so it missed the final element when that element occupied the first slot of a new part. The same bound skipped that element when restoring a font, dropping cached style and font indices, validating the document, and counting final blocks. Blaze includes the slot in all five passes.

Reproduced with a live element in slot 4096. Changing that element from `display: block` to `display: inline` invalidated the saved node hash but recomputed the same fingerprint. The loaded-style pass left its font unset, the validator accepted the missing style and font, and the final-block count missed it. The [document cache test](../../../tests/unit/engine/document_cache.cpp) covers the final slot across these passes. The parsed-book format stays compatible. A changed style fingerprint rebuilds the affected saved layout, and rendering policy version 26 refreshes Kobalt's derived layout caches.

**Code:** `tinyNodeCollection::calcStyleHash` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** the same part-count calculation is present in the five passes at `a459d926` by source inspection.

### Converted FictionBooks share the parsed-book budget

Blaze indexes a complete converted source as a separate `.fb2.cr3` entry. The engine worker renames the staged file into the cache and records its actual size. Opening a conversion moves it to the front of the same access list as parsed books. The book prefix lets explicit eviction remove both entries. Replacing an obsolete rendered layout leaves the converted source available.

**Code:** `ldomDocCache::koblazeChapters` and `ldomDocCacheImpl::removeObsolete` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp). The [document cache test](../../../tests/unit/engine/document_cache.cpp) exercises mixed eviction and reuse.

### An interrupted directory index write loses cached books

**Summary:** Opening `cr3cache.inx` for writing truncates the previous index before the replacement is ready. A short write can also return success.

On a Mac, limiting file writes to 12 bytes during a reorder left a 12-byte index. The next initialization discarded both entries and the following one deleted both unlisted files. Blaze writes a sibling file, checks the byte count and syncs it before renaming it over the index. Only a successful rename updates the remembered size and checksum, so a failed update can be retried.

**Code:** `ldomDocCacheImpl::writeIndex` and `writeDirectoryIndex` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** Present upstream at `a459d926` by source inspection.

### The cache index is rewritten only when its length changes

**Summary:** `cr3cache.inx` keeps an old file order and old sizes when the new index has the same length.

`ldomDocCacheImpl::writeIndex` compares `buf.getCRC()` with the CRC of the old file to skip identical writes. `getCRC()` covers the whole buffer, including the CRC32 that `putCRC` just appended. A CRC32 over data followed by its own little-endian CRC32 is a constant for a given length, and the fixed magic in front does not change that. So the compare only checks the length, and a reordered index (`moveFileToTop`) or a changed size is not written. We confirmed the constant with zlib. Blaze takes the CRC before `putCRC`, and `readIndex` records the same CRC of the file it read.

The index is written again only when a new cache file changes its length. Until then, reopening books only reorders the list in memory, and the next session reads the old order. `reserve()` deletes from the end of that list when the cache is full, so a book that was opened recently but added early can lose its cache first, and the next open parses the book again. Nothing is lost but time.

Reproduced: create caches for A and then B, close, open A again, close. Upstream's index still lists B first. With Blaze's change, A is first.

**Code:** `writeIndex` and `readIndex` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### A new contents root has an unset page-number field

The contents root uses its percentage field to record which pagination produced its page numbers. Its constructor now initializes the field to zero, which marks the page numbers as needing calculation. The pinned upstream constructor leaves it unset, and the serializer reads it. The [document cache test](../../../tests/unit/engine/document_cache.cpp) reproduced the unset value in a newly constructed root.

**Code:** `LVTocItem(ldomDocument *)` in [lvtinydom.h](crengine/include/lvtinydom.h).

**Upstream:** present upstream.

### Images ignore `object-fit: contain`

**Summary:** HTML images stretch to their element box even when the CSS asks them to preserve their intrinsic proportions.

Blaze stores `object-fit` in the computed style. For `contain`, the image painter fits and centers the artwork inside the existing box using the source dimensions. The default `fill` uses the entire box. This keeps line layout the same and leaves inline SVG scaling to SVG.

Reproduced on unmodified Blaze with a portrait PNG in a landscape-sized element. [The image proportions check](../../../tests/unit/engine/image_proportions.cpp) measures the resulting artwork at reader density and after cached reopening.

**Code:** `drawFormattedImage` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), and the property parser in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** absent in the recorded revision. Verified by reading the parser and image painter.

### Images with a width and a height are stretched when a maximum applies

**Summary:** an `img` with both `width` and `height` set keeps one of them when `max-width` or `max-height` clamps the other.

In `getStyledImageSize`, a set width is clamped to `max_width`, but a set height stays as it is. With `enforce_page_constraints`, the maximum is also the page size. So `<img style="width: 1200px; height: 800px">` on a 600 px wide page is drawn 600 × 800. Blaze scales the other side by the same factor, rounds once, and keeps at least one pixel on each side. Minimum sizes still win over the ratio. SVG viewports and automatic sizes keep upstream's rules.

Browsers follow CSS 2.1 here and stretch such an image when the author's own `max-width` applies, which is why authors write `height: auto`. Blaze keeps the ratio in that case too. Upstream may want to keep the ratio only when the page size is the limit.

Kobalt's regression is [tests/unit/engine/image_proportions.cpp](../../../tests/unit/engine/image_proportions.cpp).

**Code:** the `Kobalt:` comment in `getStyledImageSize` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream.

### Collapsed table borders lose the right and bottom edges of inner cells

**Summary:** with `border-collapse`, a border that is set only on the right or bottom of an inner cell disappears.

Upstream compares each cell edge only with the row, the row group and the table. It does not compare it with the adjacent cell. Then it removes the right and bottom borders of every cell that is not on the right or bottom edge of the table, so that each shared edge is drawn once. A border that only the left cell or the upper cell sets is lost. Upstream also ignores `border-style: hidden` and columns. Blaze also compares adjacent cells, columns and column groups, gives `hidden` priority, then the width, then the owner (cell, row, row group, column, column group, table), as in CSS 2.1. Because a cell now reads its neighbours' original styles, Blaze writes the new styles after the loop. The same code also maps borders for vertical text, which upstream does not need.

The comparison with adjacent cells searches only the rows that can hold a neighbour: the rows of the cell and as many rows above it as the largest row span in the table. A search of every row for every cell took 2.5 seconds for a table of 8000 rows on a Mac, with no point where a stop request could end it. It now takes about 0.1 seconds.

**Code:** `collapse_border` and the cell pass after it in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream. We found this by reading the code and did not render a table in upstream.

### Navigation documents with several epub:type values are missed

**Summary:** `<nav epub:type="toc landmarks">` is not found as a table of contents.

`epub:type` is a list of tokens separated by spaces. Upstream compares the whole value with `"toc"`, `"landmarks"` and `"page-list"`. Blaze splits the value and matches each token.

**Code:** the navigation document code in `ImportEpubDocument` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** present upstream.

### linear="no" is stored on the manifest item, not on the spine slot

**Summary:** an item that appears twice in the spine gets one linear flag for both places.

Upstream stores `nonlinear` on the shared `EpubItem`, so the last spine reference wins. The `EpubItem` copy constructor and assignment drop `nonlinear`, and the default constructor leaves it uninitialized. Blaze keeps one flag for each spine slot in `linearFlags`. Real books rarely list an item twice.

**Code:** `linearFlags` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** present upstream.

### Zero-width no-break space shows as a question mark

**Summary:** U+FEFF can draw as the default character, and it makes a line go through right-to-left processing.

`getReplacementChar` puts U+2060 in its group of characters that can be ignored, but not U+FEFF, so a font without U+FEFF draws the default character. `getCharIndex` also returns glyphs for U+200B, U+2060 and U+FEFF when a font has visible control pictures for them. Blaze adds U+FEFF to the group and returns no glyph for these three characters. Separately, `lStr_isRTL()` counts U+FEFF as right-to-left because it is in the Arabic Presentation Forms-B block. Blaze ignores it there when Blaze's shaping options treat the joiner as plain. Upstream would need its own rule for that part.

**Code:** `getReplacementChar` and `getCharIndex` in [lvfntman.cpp](crengine/src/lvfntman.cpp), and the `Blaze:` comment on U+FEFF in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

### Resize gives the old screen size to device media queries

**Summary:** after a resize, `device-width`, `device-height` and `device-aspect-ratio` media queries see the previous screen size.

`LVDocView::Resize` calls `m_doc->setScreenSize(m_dx, m_dy)` before it stores the new `dx` and `dy` in `m_dx` and `m_dy`. Blaze passes `dx` and `dy`. Only the `device-*` features read the screen size. `width`, `height`, `aspect-ratio` and `orientation` read the page size and are not affected, so few books see this.

**Code:** `LVDocView::Resize` in [lvdocview.cpp](crengine/src/lvdocview.cpp).

**Upstream:** present upstream.

**Last check.** CREngine passes the new dimensions to `setScreenSize` in [`50b77f00`](https://github.com/koreader/crengine/commit/50b77f00f22b58a72e76b1e0a2f41131a429d636).

### Case-insensitive search misses uppercase spellings

**Summary:** lowercasing each letter separately misses `Straße` when searching for `STRASSE`.

Blaze asks utf8proc for full case folding during search normalization. Both letters in the expansion of `ß` point to the same source character. The [search test](../../../tests/unit/engine/search.cpp) compares the source positions returned for both spellings.

Page search also skips consecutive hits with the same source range. Otherwise searching for `s` in `ß` returned the same letter twice.

**Code:** `decomposeFindTextChar` and `appendFindTextMatchRange` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** the search at `a459d926` lowercases individual characters after decomposition and appends every matching range.

### Search joins words across a hard line break

**Summary:** searching `cat<br/>dog` in Blaze found `catdog` and missed both `cat` and `dog` as whole words. A dictionary lookup on either word returned `catdog`.

The enhanced search walks visible text nodes in the same block. It skips `<br>` because the element has no text. Blaze ends the search buffer at each visible `<br>` in both directions. Word selection uses the same check. Inline styles and hidden breaks still let a word continue into the next text node.

**Code:** `buildForwardEnhancedSearchBlock`, `buildReverseEnhancedSearchBlock` and `isVisibleBreak` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp). The `hardBreaks` test in [search.cpp](../../../tests/unit/engine/search.cpp) covers search and lookup.

**Upstream:** present upstream. We checked the search code at `a459d926`. The dictionary lookup uses Kobalt's adapter.

### Page text can take the first line of the next page

**Summary:** `getPageText` can return the first line of the following page, because the end of the page range is found by scanning from a row that already belongs to that page.

`getPageDocumentRange` scans upward from `end_y = page->start + page->height` for the last position on the page, and accepts it when its top is at most `end_y`. The row at `end_y` is the first row of the next page. When a line starts exactly there, the scan finds that line and its top passes the check, so the page text takes it. The last page of a chapter, for example, can take the first line of the next chapter. This is not specific to one script: it happens with plain English text and with a right-to-left Arabic book.

For page text, Blaze starts the scan one row higher, on the last row of the page, and keeps the check at `end_y`. The check has to stay there: the caret after the last character of a wrapped line sits at the top of the next line, which is `end_y` for the last line of a page. An earlier Blaze version moved `end_y` itself up one pixel, and that left out the last line of every page. Link collection keeps the old scan.

Reproduced in Blaze: with upstream's scan, two tests fail, and with Blaze's scan, both pass. One is a paragraph of numbered words followed by a short chapter, which checks that each page keeps its last line and leaves out the next chapter (`pageExcerptsKeepTheirLastLine` in [page_layout.cpp](../../../tests/unit/engine/page_layout.cpp)). The other is the Arabic book (`pageExcerptsStopAtTheVisibleBoundary` in [multilingual.cpp](../../../tests/unit/engine/multilingual.cpp)).

**Code:** `getPageDocumentRange` in [lvdocview.cpp](crengine/src/lvdocview.cpp).

**Upstream:** present upstream.

**Last check.** CREngine checks the last character against an exclusive page boundary in [`4ceabc02`](https://github.com/koreader/crengine/commit/4ceabc02c42ec545d592cc49bdc3ce3cdbca670e) and applies the change to links too. Blaze adjusts the scan for visible text only.

### In-page footnotes miss links with percent-encoded ids

**Summary:** a footnote link such as `href="notes.xhtml#n%C3%A9"` does not find its footnote for the page.

When the renderer records footnote links for the page splitter, it takes the text after `#` as it is. `convertHref` does not decode that part either, while the footnote's own `id` holds the plain characters. So the ids do not match, and the footnote is not placed on the page. Blaze decodes the id with `DecodeHTMLUrlString` in the five places that call `addLink`.

**Code:** the `addLink` calls in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** present upstream. We found this by reading the code and did not reproduce it.

### Saved positions add unknown element names to the document

**Summary:** parsing an XPointer with an unknown element name registers that name in the document.

`createXPointerV1` and `createXPointerV2` call `getElementNameIndex(name)`, which adds a new id for an unknown name. A stale or foreign bookmark then changes the name table of the document, which the cache file also stores. Blaze uses a lookup that does not add names, `findElementNameIndex`, and returns a null XPointer.

**Code:** `createXPointerV1`, `createXPointerV2` and `findElementNameIndex` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Legacy HTML font sizes can wrap at either limit

`<font size="-4">` used unsigned subtraction and selected the largest size. Large decimal values could also wrap to a small size. Blaze bounds the magnitude while reading the digits, applies the relative adjustment as a signed value, and clamps the result to the [legacy font size range](https://html.spec.whatwg.org/multipage/rendering.html#rules-for-parsing-a-legacy-font-size).

Reproduced with a live style declaration. The [native CSS test](../../../tests/unit/engine/css_class_index.cpp) checks the computed size, and rendering policy version 26 rebuilds layouts that may have used the wrapped value.

**Code:** `apply_cr_apply_func` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** the same unsigned digit accumulation and relative subtraction are present at `a459d926` by source inspection.

### Changing the fallback list leaves the next font cached

A font can cache its first fallback and its next fallback when the font itself is used as a substitute. Changes to the fallback list or adjusted sizing now clear both cached lookups, including known misses. Font wrappers forward those resets to the wrapped face.

Reproduced with a live fallback font. A glyph kept its old advance after replacing the next font or changing adjusted sizing. A cached miss also skipped a newly added fallback, and a small-caps face kept its old primary fallback. The [shaping test](../../../tests/unit/engine/fast_shaping.cpp) covers these cases. Rendering policy version 26 rebuilds saved layouts that may contain the old metrics.

**Code:** `LVFreeTypeFontManager::clearInstanceFallbacks` and `LVFontProxy` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** both setters clear only the first fallback, and the font wrapper lacks reset forwarding, at `a459d926` by source inspection.

### Individual border corners drop the second radius

An individual corner accepts a horizontal radius followed by an optional vertical radius. The parser used the horizontal radius for both dimensions when the values were separated by a space, and `@supports` rejected the declaration. Blaze reads the second value and continues to accept the previous slash form. Document cache format version 21 refreshes stored styles. [CSS Backgrounds and Borders, §4.1](https://www.w3.org/TR/css-backgrounds-3/#corner-radii)

Reproduced with the declaration compiler. The [native CSS test](../../../tests/unit/engine/css_class_index.cpp) checks the computed radii and `@supports`.

**Code:** `LVCssDeclaration::parse` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** the same slash-only condition is present at `a459d926` by source inspection.

**Last check.** CREngine accepts two space-separated values in [`60c05778`](https://github.com/koreader/crengine/commit/60c05778b806b62a50d25e36fb4364404db9a933). Blaze also accepts the older slash syntax.

### Large CSS numbers wrap

**Summary:** a length of 8388608 or more wraps, so `width: 16777217px` computes to 1px.

`parse_number_value` collects the digits in an `int` and stores the value times 256. Both steps overflow for large numbers. `8388608px` became a negative length and `16777216px` became zero. Blaze stops the number at the largest value that fits.

Reproduced in Blaze: a `div` with `width: 8388608px` and a background was 1 pixel wide where a width of 300px filled the page. The [native CSS test](../../../tests/unit/engine/css_class_index.cpp) checks the computed lengths.

**Code:** `parse_number_value` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** the same arithmetic is present at `a459d926` by source inspection.

### Recursive font fallback overwrites the active shaping run

**Summary:** a fallback can reuse the same cached face while the outer run still needs its HarfBuzz buffer.

When IBM Plex Sans shapes `AشB`, a chain containing the same face can re-enter it to shape the Arabic character. In the previous Blaze build, the nested call changed the outer buffer's script to Arabic. The trailing Latin glyph then lost its SVG spacing adjustment. This also happened when a third face came first in the fallback chain. Each recursive call now uses its own HarfBuzz buffer and restores the caller's buffer on return. The normal path continues to reuse its buffer. The [shaping test](../../../tests/unit/engine/fast_shaping.cpp) checks widths, raster pixels and SVG adjustment flags.

**Code:** `HarfBuzzBufferScope` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream. The pinned source uses one buffer per face, re-enters the cached face through fallback, and reads the buffer script again after the nested call. This was confirmed by reading; the regression was reproduced in Blaze.

### Drawing reads an unset word index

**Summary:** `LFormattedText::Draw` can read `lastWordSrcIndex` before it is set.

When the first word of a line is hidden or has `color: transparent`, the loop skips the first assignment, and the value is read uninitialized. The variable is also `lUInt16`, which cannot hold a "no word yet" value. When the garbage value matches, an underline or strike-through can be drawn back over the gap before the word. Blaze uses an `int` that starts at `-1`.

**Code:** `LFormattedText::Draw` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

### Fonts that fall back to themselves are never freed

**Summary:** a font whose fallback font is itself, or a font in a fallback ring, stays alive until the process ends.

`GetFallbackFont` with an empty face name returns the first fallback face. When the main font is that face, at the same size, weight and style, the instance cache returns the same object, so the font's fallback is itself. This happens when a user picks one of the fallback fonts as the main font. `LVFontInstanceCache::gc()` only drops fonts with one reference, so it never collects such a font. Blaze clears the font references of every cached font in `~LVFreeTypeFontManager`. This fixes the leak at shutdown only, so KOReader, which keeps the font manager until it exits, gains little. During a run, the fonts still stay in the cache.

We checked that `GetFallbackFont` returns the main font object itself when the main face is the first fallback face. We did not measure the leak.

**Code:** `~LVFreeTypeFontManager` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream.

### The GIF decoder leaks its color table when a source is decoded again

`LVGifImageSource::DecodeFromBuffer` allocated the global color table on each decode and freed only the last one. Decoding one source 1000 times lost 999 tables in the macOS leak checker. Blaze frees the previous table first. The engine makes a new source for each image lookup, so a book did not show the leak.

**Code:** `LVGifImageSource::DecodeFromBuffer` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** the same allocation is present at `a459d926` by source inspection.

### The last page loses a deferred footnote

Upstream can start a page of deferred notes after the last flush. Blaze now places the note when processing its citation, so the last flush includes the note even if it needs a page of its own.

Reproduced in Blaze with an EPUB whose last line links to an earlier note and in the [layout interrupt test](../../../tests/unit/engine/layout_interrupt.cpp). The reference remained visible, but the note did not appear below the text.

**Code:** `PageSplitState2::addFootnoteToPage` and `splitToPages` in [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp).

**Upstream:** found the same final flush by reading `a459d926`. [spfenwick’s fix](https://github.com/spfenwick/crengine/commit/06559e63d7) also handles notes carried between partially rendered fragments. Blaze only needs the end-of-book fix.

**Last check.** CREngine explicitly flushes the remaining notes-only page in [`f1f721ba`](https://github.com/koreader/crengine/commit/f1f721ba21f992b315d4bd40f4bb7fd6b6e88a3f). Blaze accounts for the note while processing its citation.

### Expanding a full-page table drops its footnotes

A single-column table initially records its footnote references on the lines in each cell. When full-page sizing grows the rows, the page splitter receives whole rows instead of those lines. The expanded rows now retain the references from their recorded lines. Each row also owns its temporary line context, so changing how the row is split cannot leave the context allocated.

Reproduced by laying out a full-page single-column table in an EPUB, in the [layout interrupt test](../../../tests/unit/engine/layout_interrupt.cpp). Its note in the next spine item disappeared from the page notes, while the unexpanded table retained it. Rendering policy version 26 rebuilds the affected layouts.

**Code:** `CCRTable::renderCells` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** the full-page table expansion is specific to Blaze. The recorded revision `a459d926` does not switch the row split mode after recording the cell lines.

### Page continuations lose their writing mode

**Summary:** a page that starts with a line moved from the previous page, or with the rest of a sliced line, has no writing mode.

The splitter resets the page mode when it flushes a page. A line that then moves to the new page intact, or the rest of a line taller than a page, did not set the mode again, so the new page kept `css_wm_inherit`. Blaze records the mode of that line on the receiving page. A discarded margin does not set the mode. Rendering policy version 26 refreshes cached page metadata.

Reproduced with lines given straight to the page splitter. A vertical line of 250 pixels on pages of 100 gave three pages, and the second and third had no mode. The trial in the [layout interrupt test](../../../tests/unit/engine/layout_interrupt.cpp) runs when `KOBALT_PAGE_SPLITTER_EXPECT` is set.

**Code:** `PageSplitState2::addLinesToPage` in [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp).

**Upstream:** not upstream. The per-page writing mode is a Blaze feature.

### A failed buffered read terminates the host

**Summary:** A failed seek or a short read while filling a block calls `exit(-1)` in `LVCachedStream::Read`.

The stream links each block into its cache before it reads the bytes. On failure Blaze removes the incomplete block, reports zero bytes read and leaves the position unchanged. A retry reads the missing bytes again. Found by reading the code.

**Code:** `LVCachedStream::fillFragment` and `Read` in [lvstream.cpp](crengine/src/lvstream.cpp).

**Upstream:** Present upstream at `a459d926` by source inspection.

### Directory entries and large files

**Summary:** A directory scan reads uninitialized file information if `stat` fails. Two large-file diagnostics omit the path required by their format string.

A file can disappear between `readdir` and `stat`. On 32-bit Linux a large inode number can also make `stat` fail. Blaze uses `stat64` where available on Linux, skips entries it cannot inspect and supplies the file name to both diagnostics. Found by reading the code.

**Code:** [lvstream.cpp](crengine/src/lvstream.cpp).

**Upstream:** Present upstream at `a459d926` by source inspection.

## Hardening

### HTML encoding names must fit the output buffer

**Summary:** Blaze applies the XML encoding name limit of 20 bytes to HTML charset names too.

**Code:** `detectXmlHtmlEncoding` in [crtxtenc.cpp](crengine/src/crtxtenc.cpp).

**Upstream:** present upstream by source inspection. The HTML path copies the full name into the caller's buffer.

### Word measurements need space for every character

**Summary:** a word can fit on a line even if it has more than 512 characters. Combining marks can add characters without increasing the width.

Blaze keeps the small width and flag arrays on the stack and allocates larger arrays for longer words.

**Code:** `createXPointer` and `getBoxRect` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream by source inspection. All three measurements use fixed arrays.

### Book elements can have the same names as layout nodes

**Summary:** Blaze treats `floatBox`, `inlineBox` and `cloneNode` in case-sensitive markup as unknown book elements. It adds the same prefix to both tags so that the layout code only sees internal nodes under these names.

**Code:** `LVXMLParser::Parse` in [lvxml.cpp](crengine/src/lvxml.cpp).

**Upstream:** present upstream by source inspection. The parser passes these names through to the document.

### A legacy font face sets only the family list

**Summary:** Blaze stops the `face` attribute at the first semicolon or brace before it builds a CSS declaration.

**Code:** `apply_cr_apply_func` in [lvstsheet.cpp](crengine/src/lvstsheet.cpp).

**Upstream:** present upstream by source inspection. The declaration includes the full attribute value.

### A GIF can make the decoder write and read outside its buffers

**Summary:** the GIF decoder trusts the LZW code size, the end of the image data and the length of an extension.

The LZW code size comes from the file. `CLZWDecoder::Init` fills three tables of 4096 entries up to `(1 << size) + 1`, so a code size of 12 or more writes past them on the stack. A code has at most 12 bits, and Blaze rejects a frame with a code size above 11.

The loop that sizes the image data accepts data blocks that end exactly at the end of the file, with no terminator. The loop that copies them had no bound and read the byte after the buffer. A value other than zero there continued the copy past the end of both buffers. Blaze stops the copy at the end of the file and keeps the complete data.

A graphic control extension was read at fixed offsets up to six bytes after its introducer. Blaze reads the transparent color only when those bytes are in the buffer.

After a clear code the decoder accepted the next free code as the first data code. That code has no table entry yet, and the tables are members of a decoder on the stack that nothing clears. The decoder followed whatever links the stack held, up to an index far outside the tables. Blaze accepts only a code that is in the table there.

Reproduced in Blaze with AddressSanitizer: a stack overflow write in `CLZWDecoder::Decode` for code sizes 12 and 20, also from an `<img>` in a book chapter, a read after the buffer for the missing terminator and for a file that ends with `!`, and a read outside the decoder for the code without an entry. That last file also decoded to different pixels for different stack contents in an ordinary build. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) holds the four files. Only an instrumented engine reports the two reads after the buffer.

**Code:** `LVGifFrame::DecodeFromBuffer`, `LVGifImageSource::DecodeFromBuffer` and `CLZWDecoder::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** the same code is present at `a459d926` by source inspection.

### A very large SVG size overflows and reaches the rasterizer

**Summary:** an SVG with an intrinsic size above about 7 million pixels becomes a negative size, then a 65535 pixel one.

`scaleForRenderDPI` multiplies the intrinsic size by the render density in 32 bits. At 300 dpi the result wraps to a negative number. The text formatter stores the size in 16 bits, and the image is drawn at 65535 by 65535. LunaSVG then writes outside its bitmap. With a large `viewBox` and no size, the same overflow gives an image 1 pixel wide and 65535 high, which adds about 86 blank pages.

A size that fits in an int still overflows when two sides are multiplied. The text formatter's `resizeImage` multiplies the page height by the image width to keep the ratio. For an image of 3125000 by 1562500 and a page height of 730, the product passes 2^31. The result depends on the compiler: a plain `-O3` build gave 504 by 252, the same build with AddressSanitizer gave -1288 by 730, and the image was not drawn. The CSS sizing rules in `getStyledImageSize` multiply sides the same way.

Blaze reduces an intrinsic SVG size above one million pixels, both sides together, does the density scaling in 64 bits with a limit, and refuses to rasterize a size that is not positive or is above 64 megapixels. `resizeImage` and the ratio helper in `getStyledImageSize` multiply in 64 bits.

Reproduced in Blaze: `<img>` with an SVG of 1e8 by 1e8 crashed in `lunasvg::Document::renderToBitmap` when the page was painted, and an inline SVG with `viewBox="0 0 20037508 10018754"` turned 7 pages into 94. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) paints both, and checks that the map is drawn at the column width.

**Code:** `scaleForRenderDPI` and `getStyledImageSize` in [lvrend.cpp](crengine/src/lvrend.cpp), `resizeImage` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), `LVSvgImageSource::LoadSVGDocument` and `LVSvgImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** the 32-bit scaling and the cast are present at `a459d926` by source inspection. So are the 32-bit products in `resizeImage` and in the `getStyledImageSize` sizing rules. Rendering at the target size is a Blaze change.

### Deeply nested elements overflow the stack

**Summary:** the document writers create elements at any depth, and layout and drawing call themselves once for each level.

Each level of block elements uses about 1.4 KB of stack in a 64-bit ARM build (`DrawDocument`) and about 1.1 KB in the 32-bit Kobo build (`renderBlockElementEnhanced`). An inline-block uses about 4.5 KB. A secondary thread on macOS has 524 KB, which is about 340 levels of `div`.

Blaze stops creating elements at `MAX_ELEMENT_DEPTH`, 56 levels. A deeper tag creates no element: its attributes are dropped, and its text and children go to the deepest element. The matching end tag is counted and dropped too. The deepest element must accept text, or the parser would drop that text. A table or a row at the limit therefore still gets its row and its cell.

The limit is below `MAX_DOM_LEVEL`, 64, on purpose. `ldomXPointerEx` holds at most that many levels, and search and other code that walks the tree with it do not reach text below it. With 56 levels the text of the deepest element stays in reach, with room for a few boxes that layout adds. Layout wraps each float and each inline-block in a box of its own. A chain of more than about 30 of those is still deeper than 64 levels after layout: Blaze draws its text, and search does not find it.

Reproduced in Blaze: a chapter with 10,000 nested `div`, `span`, list or table elements stopped on the guard page of a 512 KB stack. With the limit the same chapters use at most 104 KB, and 256 KB for inline-blocks. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) runs them on such a stack, prints the stack that each one used and searches for the deepest text.

**Code:** `ldomDocumentWriter::OnTagOpen` and `ldomDocumentWriterFilter::OnTagOpen` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), `MAX_ELEMENT_DEPTH` in [lvtinydom.h](crengine/include/lvtinydom.h).

**Upstream:** the writers at `a459d926` have no depth limit, by source inspection.

### A document can use up the 16-bit name ids

**Summary:** the counters for new element, attribute and namespace names have 16 bits and no limit.

Unknown names get ids from 512 up. The element name that gets id `0xFFFE` equals the stop tag of the document writer, and closing it calls `Stop()` on a parser that the EPUB importer does not set. After `0xFFFF` the counter wraps, and a new attribute name gets the id of a built-in one, for example `style`. Blaze stops the counters at `0xFFEF`. Every further new name shares that id, so the document opens and built-in names keep their meaning.

The name index was sorted again for each new name. With tens of thousands of names that took 40 seconds on a Mac, and it takes longer with a `qsort` that does not detect sorted input. Blaze inserts a new name at its sorted place.

Reproduced in Blaze with a chapter of 65,100 element names and 65,000 attribute names: a null pointer call in `ldomDocumentWriter::OnTagClose`, and red text from a new attribute that was read as `style`. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) opens that chapter. Only a crafted or broken book does this.

**Code:** `addUnknownName` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and `LDOMNameIdMap::AddItem` in [lstridmap.cpp](crengine/src/lstridmap.cpp).

**Upstream:** the same counters and the same sort are present at `a459d926` by source inspection.

### Obfuscated fonts inflate without a limit

**Summary:** an obfuscated font is inflated in full, whatever its size, and the output buffer is copied again for every kilobyte it grows.

The limit for an embedded font checks the size of the member in the archive. `try_buffer_decompress` then inflates it with no limit on the output. It also grows the buffer to an exact size each time, so the copies grow with the square of the output. A 16 KB member of zeros inflated to 16 MB in 1.5 seconds with a peak of 1 GB of memory, and a 65 KB member to 64 MB in 16 seconds with 4 GB. Input that ends inside the stream made the loop grow the buffer without end.

Blaze stops at the embedded font limit and returns the data as it was, which is then not a font. It doubles the buffer when it grows, and it stops when `inflate` reports no progress with room left. The 64 MB case now takes 19 ms.

Reproduced in Blaze through the engine's container stream. In Kobalt, `Publication::inspect` rejects such a book before the engine opens it, because the result is not a font. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) opens a book whose font inflates to 17 MB without that inspection.

**Code:** `try_buffer_decompress` in [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** the same loop is present at `a459d926` by source inspection.

### SVG files that reference each other recurse without end

**Summary:** an SVG image that refers back to an image being drawn can overflow the stack.

An SVG `<image>` that points to the same SVG file is drawn by `lunasvgDrawImageHelper`, which decodes that SVG again, which reaches the same `<image>`. LunaSVG has no guard: its image element calls the host's draw helper each time. Blaze keeps a per-thread list of the SVG sources being drawn. It stops at a repeat, by stream or by name, and at a depth of 16, which also covers unnamed data streams. Each caller keeps its source alive.

Reproduced: an EPUB whose `a.svg` draws `a.svg` overflowed the stack without the guard and drew normally with it. Only a crafted or broken book does this.

**Code:** `SVGRenderScope` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### A full disk ends the process

**Summary:** a failed cache write calls `crFatalError`.

`saveNodeData`, `compact` and `swapToCache` stop the process when a write to the cache file fails, for example on a full SD card. Blaze keeps the chunk in memory, logs the error and returns it. The `saveNodeData` part is mixed with a return type change for Blaze, so take only the `crFatalError` removals.

**Code:** `saveNodeData`, `compact` and `swapToCache` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Reading a damaged page list can allocate billions of entries

**Summary:** `LVRendPageList::deserialize` trusts the page count from the cache, and keeps a partial list after a failure.

The page count `len` comes from the cache file and goes to `reserve(len)` and the read loop without a bound. The loop keeps allocating a page record for each count after the buffer error, so a damaged count can ask for up to 4 billion records. After a failure, the partial list stays, and `has_nonlinear_flows` keeps an old value because the function only sets it to true. Blaze checks the remaining buffer before it reads, bounds the count by the smallest page record, and clears the list and the flags on any failure.

`CacheFile::read` checks a hash of each block before this runs, so random damage on disk does not get here. Only a writer bug or a crafted cache file does.

Reproduced at a smaller scale: a count of 5 million in a 76-byte buffer took 746 MB of memory before the reads failed. Blaze returns at once.

**Code:** `LVRendPageList::deserialize` and `LVRendPageInfo::deserialize` in [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp). Blaze's page record has extra fields, so take the checks, not the record layout.

**Upstream:** present upstream.

### Highlight rectangles read before the text for a start without an offset

**Summary:** `ldomXRange::getSegmentRects` reads `nodeText[-1]` when the range starts at a text node pointer that has no offset.

A position such as `…/p[1]/span[1]/text()[1]`, without `.N`, makes a pointer to the text node with offset -1. `getSegmentRects` handles the start of a node only for offset 0, and then checks `nodeText[startOffset]` for a leading space. With -1 that reads the character before the text. Blaze starts such a range at offset 0, so it gets the same rectangles as `text()[1].0`.

Reproduced in Blaze with AddressSanitizer: rectangles for a saved range with that start reported a `heap-buffer-overflow` 4 bytes before the node text in `ldomXRange::getSegmentRects`. The [EPUB compatibility test](../../../tests/unit/engine/epub_compatibility.cpp) compares the rectangles of both starts. Only an instrumented engine reports the read. A position without an offset needs damaged or hand-made saved data; we did not try it in KOReader.

**Code:** `ldomXRange::getSegmentRects` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** the same code is present at `a459d926` by source inspection.

### Mutable nodes leak when a document is destroyed

**Summary:** element and text nodes that are still mutable when the document is destroyed are never freed.

`~ldomDocument` unregisters the document before `~tinyNodeCollection` frees the nodes. A node then cannot find its document, so `onCollectionDestroy` returns early and frees nothing. Blaze frees those nodes with `destroyNodes()` while the document is still registered.

This matters less than it looks. The parser persists each element when it closes it, and text goes straight to persistent storage, so a parsed document has no mutable nodes. We parsed and deleted an OPF-sized document 50 times with the fix taken out and saw no growth. The leak needs nodes that are changed later and not persisted again. We did not search KOReader for such a path.

**Code:** `ldomDocument::~ldomDocument` and `destroyNodes` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### The formatter can loop on a character that it cannot measure

**Summary:** when `measureText` fits zero characters, the measuring loop in `LVFormatter` starts again at the same character, without end.

The loop measures each text run against a width of `0x7FFF`. When the first character alone is wider, `measureText` returns 0, the loop sets `i = start`, and it reaches the same measure again. Blaze takes one character with zero width and moves on. In horizontal text this needs one character wider than 32,767 pixels, and our attempt with `letter-spacing: 32700px` at 200 px did not hang. Blaze needs the fix because vertical text measures against the page height.

**Code:** the `Blaze:` comment in `LVFormatter` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

### GIF decoding reads uninitialized bytes

**Summary:** the GIF decoder reads up to three bytes after the image data that were never written.

`LVGifFrame::DecodeFromBuffer` allocates `stream_buffer_size + 3` bytes and copies the data, but does not set the three extra bytes. `CLZWDecoder::ReadInCode` always reads three bytes, also at the end. In a valid GIF the mask drops the extra bits. In a truncated GIF, the last code can take bits from those bytes, so the last pixels can depend on old memory. Blaze sets the three bytes to zero. We did not reproduce it: MemorySanitizer does not run on our Mac, and AddressSanitizer does not report reads of uninitialized memory.

**Code:** `LVGifFrame::DecodeFromBuffer` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### The JPEG error path depends on an indeterminate pointer

**Summary:** after a libjpeg error, the C standard does not promise that the JPEG decoder frees the right row buffer.

`LVJpegImageSource::Decode` keeps its row buffer in a plain local variable that changes after `setjmp`. After `longjmp`, the standard makes the value of such a variable indeterminate, and the error path calls `delete[]` on it. In practice the code passes `&buffer` to `jpeg_read_scanlines`, so compilers keep the variable in memory. We made a stream fail halfway through a 512 × 512 JPEG and built upstream's code with Apple clang at `-O2` and AddressSanitizer. It freed the buffer correctly, with no leak. Blaze takes the row buffer from libjpeg's own pool with `alloc_sarray`, so `jpeg_destroy_decompress` frees it on every path, and the question goes away.

**Code:** `LVJpegImageSource::Decode` in [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** present upstream.

### Drawing an image at zero size

**Summary:** `LVColorDrawBuf::Draw` does not return early for a zero width or height.

`LVGrayDrawBuf::Draw` has this guard. The color version does not, so it makes a zero-length map and can call `qSmoothScaleImage` with a zero target size. Blaze adds the same guard.

**Code:** `LVColorDrawBuf::Draw` in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp).

**Upstream:** present upstream.

### Draw buffers start with undefined colors

**Summary:** `LVBaseDrawBuf` does not set its background and text colors.

`LVGrayDrawBuf` and `LVColorDrawBuf` do not set them in their constructors either. `LVDocView::Draw` sets both before it draws, so pages are fine. `LVInkMeasurementDrawBuf` never sets them, and `LFormattedText::Draw` and `LVDrawStateSaver` read them and set them back, so they copy undefined values. We found no output that changes. A comment in upstream's `FillRect` mentions the missing value. Blaze starts with white and black.

**Code:** the `LVBaseDrawBuf` constructor in [lvdrawbuf.h](crengine/include/lvdrawbuf.h).

**Upstream:** present upstream.

### Cache file name buffer

**Summary:** the cache file name suffix fills its 16-byte buffer exactly.

The suffix `.%08x.%d.cr3` is written with `sprintf` into `char s[16]`. `getPersistenceFlags()` returns 0 or 1 today, so the result is 15 characters and the terminating zero. Any other flags value overflows. Blaze uses 32 bytes and `snprintf`, with the same name format.

**Code:** the cache file name code in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Node chunks on the stack

**Summary:** `saveNodeData` puts a variable-length array of about 64 KB on the stack.

The array holds `TNC_PART_LEN` nodes, which is 4096. Variable-length arrays are not standard C++, and 64 KB is a lot on a small thread stack. Blaze reuses one `std::vector` for all chunks.

**Code:** `tinyNodeCollection::saveNodeData` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Document fonts of a document without an index

**Summary:** `~ldomDocument` can unregister the system fonts.

A document that got no index has `_docIndex` -1, which is also the index of the system fonts. Upstream calls `UnregisterDocumentFonts(_docIndex)` without a check. Blaze skips the call for -1. It needs 16 open documents to happen.

**Code:** `ldomDocument::~ldomDocument` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp).

**Upstream:** present upstream.

### Integer overflow in the smooth scale buffer

**Summary:** the buffer size for smooth scaling is computed in `int`.

`new lUInt8[src_dy * (src_dx * 4)]` overflows for images over about 536 million pixels. Blaze uses `size_t`.

**Code:** the decoder callback in [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp).

**Upstream:** present upstream.

### Embedded font size check

**Summary:** `RegisterDocumentFont` opens the font before it checks its size, and narrows the size to 32 bits.

Blaze reads the size from the container entry first, keeps it as `lvsize_t`, and opens the stream only when the size is below the limit.

**Code:** `RegisterDocumentFont` in [lvfntman.cpp](crengine/src/lvfntman.cpp).

**Upstream:** present upstream.

### Nowrap check on a text node

**Summary:** the nowrap check can call `getStyle()` on a text node.

When two source fragments share one text node, `getNearestCommonParent()` returns that text node, and `getStyle()` returns an empty reference for it. Blaze moves up to the parent element first. Upstream adds one source for each text node, so we do not think that it can reach this case. Blaze can, because Bold Reading splits a text node into several sources.

**Code:** the nowrap check in [lvtextfm.cpp](crengine/src/lvtextfm.cpp).

**Upstream:** present upstream.

### Compiler checks

**Summary:** small changes that make the compiler check more.

The font classes mark their overrides with `override`, so a changed virtual signature fails to compile. `NB_IMP_SLOTS` is computed from the enum, which removes a hand-kept count and its `#error`.

**Code:** [lvfntman.cpp](crengine/src/lvfntman.cpp) and [lvstyles.h](crengine/include/lvstyles.h).

**Upstream:** present upstream.

### A stopped layout keeps formatter buffers and table cell contexts

**Summary:** when a layout is stopped by an exception, a text formatter does not release its buffers and a table cell does not delete its page context.

`LVFormatter` releases its buffers at the end of `format()`. Its destructor was empty. A stop that unwinds through `format()` left the flag for the shared static buffers set for the rest of the process, so every later paragraph allocated its buffers, and each later stop in such a place lost about 1.5 KB. The release also depended on which buffers the formatter used last. Blaze records whether a formatter took the static buffers and releases them once, from `format()` or from the destructor.

`CCRTable::renderCells` deleted the page context of a cell after the cell was rendered. A stop inside the cell lost about 1 KB. Blaze holds that context in a `unique_ptr`.

Reproduced in Blaze with the macOS leak checker: 20 stopped layouts lost 160 blocks from `LVFormatter::allocate` and 80 from `CCRTable::renderCells`, and none with the change. The [layout interrupt test](../../../tests/unit/engine/layout_interrupt.cpp) checks the flag after a stop inside a paragraph. In Kobalt a stop can reach these places through a flex row inside an inline-block, a float or a table cell, in a chapter that is opened ahead.

**Code:** `LVFormatter::dealloc` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp) and `CCRTable::renderCells` in [lvrend.cpp](crengine/src/lvrend.cpp).

**Upstream:** no exception passes through this code upstream. The change belongs to Blaze's cancellation.

## How Blaze opens a book in parts

This is the main reason Blaze exists, and the part of the fork that changes CREngine the most. This section explains how it works, for maintainers who know CREngine and are curious. The entries in [Changes for Kobalt's reader](#changes-for-kobalts-reader) list the same pieces one by one.

Stock CREngine opens an EPUB in one go. It parses every spine item into one `ldomDocument`, runs the style pass over the whole DOM, lays out the whole book and splits it into pages. Only then can it draw the first page. On a desktop that is quick. A Kobo Clara BW has one core and is roughly 25 to 40 times slower than a Mac for layout. On a Mac, *War and Peace* (393 spine items, about 3,500 pages) took about 570 ms to lay out as a whole, and about 12 ms for the spine item in the middle of the book and its two neighbours. Scaled by that factor, that is an estimated 14 to 23 seconds on the Clara, against well under a second. A font size change costs almost as much as the first layout, so it has the same problem.

Blaze makes that work divisible. A host can load only some spine items, lay out only part of a spine item, stop any of this work when the user does something, and build the whole book in the background without making a page turn wait for it. These pieces do not depend on each other. Kobalt uses all of them together in its Hybrid mode.

The interface is in [koblaze.h](crengine/include/koblaze.h). Koblaze was the working name of the fork, and the prefix stayed.

### Loading a window of spine items

`koblazeSetSpineWindow(first, last)` makes the next EPUB load parse only the spine items from `first` to `last`. Every other spine item still gets a DocFragment, but an empty one. So the DocFragment indices are the same as in a full load, and an XPointer such as `/body/DocFragment[37]/body/p[12]/text().120` points to the same place in the partial document and in the whole book. A negative `first` loads everything, which is the default.

Kobalt opens a book with only the spine item of the saved position. Two smaller changes make each such load cheaper. With document fonts turned off, the book's fonts are listed but not read, unless a style asks for one of them (`koblazeReadFontsFor`). And the font manager keeps the unpacked font data, so the next document of the same book does not read the font files again.

When a host supplies a chapter path instead of a DocFragment index, Blaze compares it with the resolved paths as it builds the EPUB link table. A unique match selects the initial window. The host still resolves the position and checks the anchor after layout.

The empty DocFragments normally have the same top as the first loaded spine item. When that spine item opens with a float that has a negative top margin, the layout can place them below the top of the first page. A scan forward from the top of the page then stopped at the first empty DocFragment, so the bookmark of the page was the start of the book. `ldomNode::elementFromPoint` now skips a DocFragment without height and without bottom overflow, and the scan goes on to the loaded spine item. When such a float is an image that fills the page, no content on the page starts inside it, and the backward scan gives the root or the end of the spine item before it. `LVDocView::getBookmark` and `getPageBookmark` then use the body of the spine item that the image belongs to. Reproduced with a drop cap and with an image in the [spine window test](../../../tests/unit/engine/spine_window.cpp).

### Laying out a slice of a spine item

Some books have a few very large spine items. *Ulysses* has 25. Loading one spine item does not help much there, so Blaze can also lay out part of one. `ldomDocument::setKoblazeLayoutSlice(first, last)` takes a range in characters of the spine item's text. During layout, the block renderer asks `koblazeEnterBlock()` about each block. A block outside the range gets no layout and is not drawn. A container is entered when some of its text is in the range. The slice starts on a new page, and the page splitter drops the lines before the first block of the slice, so the first page of a slice starts the same way as that page does in the whole spine item. The block before the slice is laid out too, with its lines dropped, because its margins and page-break rules decide where the first block starts. An empty block between that block and the slice, such as a rule after a heading, is laid out too. After a block that avoids a page break after it, such as a heading taller than a page at a large text size, the margin above the first block is not discarded at a page break. The whole spine item keeps it on the page before when it fits there, and moves it to the top of the next page otherwise. Only the layout that cut the slice knows which. `koblazeSliceHadStartMargin()` tells the host that a slice had such a margin, and `setKoblazeSliceStartMargin()` keeps it or leaves it out in the next layout. At the other end, a block that starts after the range is laid out too when the block before it avoids a page break after it, or when it avoids a page break before it. Without it, a range that ends in a heading leaves the heading's last line with nothing to keep it with. The page splitter then keeps the heading's lines together and can move all of them to the next page, while the whole spine item moves only the last lines, with the paragraph after the heading. The page before the heading then differs from the whole spine item's. The host passes `keepAfter` false for an exact end, such as the start of the next slice, and then nothing after the range is laid out.

Each node's character counts are computed once and kept (`koblazeTextLength`, `koblazeTextBefore`), because every slice asks for them again. Kobalt sizes a slice at about 25 pages of text, estimated from the font size and the page size, with a minimum of 2,000 characters. When the reader turns past the end of a slice, Blaze lays out the next one with the styles it already has (`koblazeRelayout`), without another style pass.

A place far in the spine item gets one longer slice that reaches it, not a chain of short ones. In Kobalt's test books, the chain could cost several times the layout of the whole book.

One block can be longer than a slice, such as a table that holds a whole chapter. Asking for more text then gives the same layout again. During layout, `koblazeEnterBlock()` notes the lowest end of the range that would let in another block. `koblazeSliceEndChangesLayout(last)` compares a new end with it, so the host can skip a layout that would not change. A block that is only there because the block before it avoids a page break counts too, because it can bring in the block after it.

### Stopping work

The parser, the style pass and the layout can all stop. The host installs a check with `koblazeSetCancelCheck()`. The parser and the style pass call it every few dozen nodes. The layout asks after each final block, through `OnRenderCancelRequested()`, a new method of the render callback. When the check says stop, the engine throws `KoblazeRenderCancelled`, which unwinds out of `ldomDocument::render()` or `LVDocView::Render()`.

After a stopped layout, the document keeps its DOM and styles, drops the unfinished pages, and starts again from the beginning on the next render. A document whose parse or style pass was stopped is not usable, and the host destroys it.

An exception that unwinds through code not written for one needs some care:

- The parser reads many kinds of files: chapters, the package file, hyphenation dictionaries. It may only stop in a chapter, so its check does nothing unless a `KoblazeParserCanStop` scope is open.
- A destructor must not throw. Destructors that do work with checks in them open a `KoblazeNoCancel` scope. The check also does nothing while another exception is already unwinding.
- The parsers delete a stopped document after its writer, because the writer's destructor still uses the document.

In Kobalt, the check asks whether other work waits for the engine. That is how a tap during background work gets the engine back within about one paragraph of layout.

### Keeping a layout while trying the next one

`koblazeSaveLayout()` keeps the current layout while Kobalt prepares the next or previous slice in idle time. If the reader turns a page, `koblazeRestoreLayout()` restores the displayed pages, block geometry, rendering methods, margin and break decisions. It invalidates the indexes built from the discarded layout.

Even when the stylesheet stays the same, layout can replace a node’s style to collapse table borders, adjust a float or resolve image dimensions. The first call to `ldomNode::setStyle` on each affected element keeps the original style reference until the layout is accepted or discarded. Restoration puts an unstyled node back at index zero. The style cache compares records by value and cannot compare two absent records. The regression test changes a width twice and restores two previously unstyled elements. The recorded upstream revision has no slice snapshots.

Native tests can pass a byte budget to `koblazeSaveLayout` for an alternative on the same styled tree. This path keeps new rectangles and rendering methods private. A missing record inherits the old rectangle. Clearing an element or excluding a block masks its old geometry. Both ordinary and persistent elements consult the same method table. The budget covers the saved page buffer, both indexes, a fixed array for the original methods and the rectangle pool. The document moves its existing method history aside until acceptance or rollback. The candidate serializes pages into the existing buffer without growing it. An unsupported style write, an exhausted rectangle pool or a larger serialization rejects the candidate. This limits the private geometry storage only. The formatter, live page list and reader caches have their own allocations. A delayed write from a `RenderRectAccessor` destructor cannot throw. The reader checks for rejection after layout and relocation, then commits the records or restores the saved pages. The ordinary reader still uses the full snapshot.

### Building the whole book in the background

Chapter pages have one weakness: the book has no real page numbers. So while the reader shows the chapter, Kobalt builds the whole book in the background. This is an ordinary full load and render.

CREngine's globals are not thread-safe: the font manager, the text language manager and the render settings, among others. So the background build runs on its own thread, but never at the same time as the thread that serves the reader. The two hand the engine to each other:

- The build installs a stop check that never cancels. When other work waits, the check blocks instead, and the build thread parks inside it, in the middle of `render()`, with its stack intact.
- While the build is parked, the reader's thread uses the engine for its chapter documents. When that thread is idle, it wakes the build, which goes on where it stopped. No work is lost, and no second busy thread competes for the one core.
- Global state that belongs to the parked document is saved when it parks and put back when it resumes. This covers the main language and its open quote levels, the base font weight and optical size, the shaping options and the open cancel scopes. The page context of a layout in progress is `thread_local`, so a chapter layout on the other thread cannot reach it. While the build is parked, other documents cannot see its parsed-book cache (`ldomDocCache::koblazeSuspend`).
- Some places can wait but must not stop, such as between two blocks that a cache save writes. `koblazePausePoint()` marks them.

Saving the parsed-book cache works in steps too. A save with a time limit goes on from the stage and node block where it stopped.

When the build is done, the reader switches to the whole book on a page turn, at the same XPointer. Idle time prepares that turn first, so it costs about as much as an ordinary one. [Rendering engines](../../../doc/engines.md) describes the Kobalt side.

### Limits

- The engine has room for 16 documents, because the document index in a node handle has 4 bits. A seventeenth document shares the nodes of another one without any error. Kobalt keeps several chapter documents open, so Blaze reports the free slots (`koblazeFreeDocumentSlots`), and the parsers refuse to create a document without one.
- Some content needs the whole book, even in chapter mode. Footnotes that the reader shows below the text that links to them are one example.
- In chapter layout, margins do not collapse across a spine item border, and each spine item starts on a new page.

### What upstream could use on its own

- Stopping work is the smallest piece and the most general one. A host could stop a layout that a second font size change has already made useless, instead of waiting for it to finish.
- The spine window gives a quick first page for a book that is not in the cache yet. Page numbers stay unknown until a full load is done.
- Counting characters once per node is a small speedup for any code that maps character offsets to nodes.

## Changes for Kobalt's reader

### Rendering outside the cache scope

**Summary:** The automatic swap after rendering runs only while the document cache is enabled. Otherwise the failed map creation prevents a later explicit save inside Kobalt's cache scope.

**Code:** [lvdocview.cpp](crengine/src/lvdocview.cpp).

**Upstream:** not upstream.

### Named FictionBook and plain text documents

**Summary:** A provider can select the FB2 or text parser for a validated UTF-8 stream. This skips archive and markup detection so short notes and literal HTML remain text.

Blaze skips Palm markup detection and author and title guessing for explicitly selected plain text. The filename supplies the title. This preserves numbered first lines and Gutenberg headers that the automatic importer can consume as metadata. Repeated Windows paths in a Cyrillic note triggered the Palm importer in a local regression test. The importer rereads the file as Windows-1252. Automatic format detection keeps the original heuristic. Explicit text preserves separator lines and trailing hyphens. When a short book uses blank lines between paragraphs, the initial queue starts at line zero. Only later refills skip a retained line.

**Code:** [lvdocview.h](crengine/include/lvdocview.h), [lvdocview.cpp](crengine/src/lvdocview.cpp), [lvxml.h](crengine/include/lvxml.h) and [lvxml.cpp](crengine/src/lvxml.cpp).

**Upstream:** The provider selection is not upstream. Reading the pinned source confirmed the Palm heuristic, charset switch, separator replacement, hyphen removal and unconditional first-line skip. The regression tests exercise these cases in Blaze.

### A named Markdown document

**Summary:** A provider can select the Markdown importer explicitly for a validated UTF-8 stream. A short note can then have a heading even when the text detector would reject it.

The importer uses MD4C with the GitHub dialect. It treats raw HTML as text and discards image sources. Only the original document is available to the reader. A single named `DocFragment` gives headings, bookmarks and highlights the same source positions as other reading sections. The title goes directly into the document properties so a filename cannot introduce markup. The host supplies a byte budget for both the Markdown source and the generated HTML. The importer checks it as MD4C emits markup and stores the final HTML size in document properties for subsequent cache loads. It rejects short reads.

**Code:** [lvdocview.h](crengine/include/lvdocview.h), [lvdocview.cpp](crengine/src/lvdocview.cpp), [mdfmt.h](crengine/src/mdfmt.h), [mdfmt.cpp](crengine/src/mdfmt.cpp) and [document_cache.cpp](../../../tests/unit/engine/document_cache.cpp).

**Upstream:** The inherited importer uses the text detector and passes the generated HTML to the document writer directly.

These changes serve Kobalt's reader on slow single-core devices. They add host interfaces that KOReader does not use. They are listed so that a maintainer who reads the diff knows what they are. [How Blaze opens a book in parts](#how-blaze-opens-a-book-in-parts) explains how they work together.

### Find the edges of a figure or decoration

The page spacing pass needs the first and last visible final blocks of a group. It walks from each end until it finds one, skipping invisible subtrees. For a decoration with `aria-hidden="true"`, the first text node with more than spaces or tabs rules out a blank decoration. This avoids collecting the entire caption or hidden text at each block.

**Code:** `BlockSpacing` in [page_spacing.cpp](extensions/page_spacing.cpp).

### Reader line spacing and floats

The reader stylesheet sets `-cr-reader-line-height` on text blocks. The declaration competes with `line-height` in the normal cascade. Blaze also computes the book's line height without this one declaration. A float and its descendants lay out their text with the book's value. This covers floated first letters, nested inline floats and floats that contain paragraphs. Parsed-book format 23 records the separate value.

When chapter-start spacing drops a forced-break margin, Blaze keeps the part occupied by an overhanging float. Opening block floats wait for the first in-flow block's top margin to collapse. Their positions use the same remaining margin as the text. If a later block clears a chapter-opening float, the forced page break stays before the float. Rendering policy version 32 repaginates with that space.

When no margin is left, the first content after the break carries it. The height of a box without text, such as an empty box with a background, also counts as that content. Otherwise the break moves below the box: the box starts on the page before, and a break after the box leaves a blank page. Rendering policy version 51 repaginates such boxes. Reproduced in Blaze ([chapter slices test](../../../tests/unit/engine/chapter_slices.cpp)).

**Code:** [lvrend.cpp](crengine/src/lvrend.cpp), [lvstsheet.cpp](crengine/src/lvstsheet.cpp), [lvstyles.cpp](crengine/src/lvstyles.cpp), and [page_layout.cpp](../../../tests/unit/engine/page_layout.cpp).

**Upstream:** The recorded revision resolves inherited percentage line height the same way. It uses a document-wide interline multiplier and has neither the Kobalt spacing declaration nor the forced-break margin rule. Compared by reading the pinned source. Reproduced both problems in Kobalt.

### Chapter layout

**Summary:** Blaze can lay out one slice of a spine item at a time, instead of the whole book.

The host selects a character range of each spine item. The block renderer calls `koblazeEnterBlock` and leaves out blocks outside the slice, and the page splitter starts the first page of a slice at the top of its first block. The EPUB importer can load a window of spine items and inserts an empty fragment for each skipped item, so saved positions keep their fragment indices. It sends the empty HTML and body directly to the fragment writer. This avoids creating a stream and running the HTML parser for each skipped item.

**Code:** [chapter_layout.cpp](extensions/chapter_layout.cpp), [spine_window.cpp](extensions/spine_window.cpp), [koblaze.h](crengine/include/koblaze.h), and the `Blaze:` comments in [lvrend.cpp](crengine/src/lvrend.cpp), [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp) and [epubfmt.cpp](crengine/src/epubfmt.cpp).

**Upstream:** not upstream.

### Saved and swapped layouts

**Summary:** a document can keep its layout aside, restore it, or swap between two layouts without a new render.

`koblazeSaveLayout` keeps the geometry, the layout method of every element, the pages and the slice. It retains styles only for nodes that layout changes. `koblazeRestoreLayout` brings them back after a stopped or unwanted layout. Alternate layouts retain every style. A full style pass drops the slice snapshot.

**Code:** `koblazeSaveLayout`, `koblazeRestoreLayout` and `LayoutSnapshot` in [lvtinydom.h](crengine/include/lvtinydom.h), `ldomNode::setStyle` in [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and [chapter_layout.cpp](extensions/chapter_layout.cpp).

**Upstream:** not upstream.

### Stopping and pausing work

**Summary:** the host can stop parsing, styling, layout and cache saves, and can pause a whole-book layout while another document uses the engine.

Parsing, the style pass and layout check a host callback at regular steps and throw to stop. The parsers free their objects when they stop. A stopped layout discards its unfinished pages. A whole-book layout on its own thread can park while a chapter layout runs, so the page context is per thread, quote levels are saved per language, and the parked document's cache is hidden from other documents. Cache saves have pause points between node blocks, and time-limited saves record each finished stage.

**Code:** [layout_control.cpp](extensions/layout_control.cpp), [koblaze.h](crengine/include/koblaze.h), and the `Blaze:` comments in [lvtinydom.cpp](crengine/src/lvtinydom.cpp), [lvxml.cpp](crengine/src/lvxml.cpp), [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp) and [textlang.cpp](crengine/src/textlang.cpp).

Note for upstream: in `saveChanges`, `_mapSavingStage` is set at the start of each stage, and `setCacheFileStale(true)` does not reset it. A time-limited save after a complete save would then skip everything. KOReader saves without a time limit, so it does not reach this today.

**Upstream:** not upstream.

### Document slots

**Summary:** the engine reports how many documents it can still create, and refuses a new one without a free slot.

The 4-bit document index wraps after 15 documents, and a new document then shares the nodes of another. Blaze keeps several chapter documents open, so `koblazeFreeDocumentSlots` reports the free slots, and the parsers return NULL when there are none.

**Code:** `koblazeFreeDocumentSlots` in [lvtinydom.h](crengine/include/lvtinydom.h), and the `Blaze:` comments in [lvtinydom.cpp](crengine/src/lvtinydom.cpp) and [chmfmt.cpp](crengine/src/chmfmt.cpp).

**Upstream:** not upstream.

### Page spacing

**Summary:** after page splitting, Blaze can spread the free space of a page over the gaps between its lines.

Each block is classified before its lines are tagged. A publisher-centered paragraph or a paragraph containing a single nonbreaking space keeps its internal spacing. This lets the prose below a chapter title expand even when the book uses paragraphs for the title and spacer.

A floated CSS first letter anchors the opening paragraph and all earlier lines on the page. A leading `span` marked `data-kobalt-initial="1"` by the reader uses the same rule while it floats to the left. Normalizing the letter removes the float and lets the paragraph adjust with the rest of the prose.

After page breaks are final, the page splitter records the lines that may move and their gaps. For each line, it checks the previous line’s page and the next page first. It uses binary search when a line goes back to an earlier page or skips ahead. Drawing and hit testing map between displayed and source coordinates. Cached pages store these fields.

**Code:** [page_spacing.cpp](extensions/page_spacing.cpp) and the `Blaze:` comments in [lvrend.cpp](crengine/src/lvrend.cpp) and [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp).

**Upstream:** not upstream.

### Splitting a complete line list in batches

**Summary:** the page splitter can pause between records without ending a page or a group of lines that must stay together.

`PageSplitState2::feed` defers the last record until its successor is available. That successor can prevent a forced break. The open page, unresolved group, flow, linked notes and skipped blank pages stay with the splitter. Only `finish` decides the final record and restores a skipped page for an all-blank document. Column balancing and spacing still run once, with the full line list.

The reader supplies the entire list at once. Native tests use `koblazeSetPageSplitBatch` to vary the boundaries and cancel between batches.

**Code:** [lvpagesplitter.h](crengine/include/lvpagesplitter.h) and [lvpagesplitter.cpp](crengine/src/lvpagesplitter.cpp).

**Upstream:** the recorded revision processes the complete list in one loop.

### Bold Reading

**Summary:** an optional mode draws the first part of each word in bold.

**Code:** [font_selection.cpp](extensions/font_selection.cpp), [lvbionic.h](extensions/lvbionic.h), and `m_readingTexts` in [lvtextfm.h](crengine/include/lvtextfm.h).

**Upstream:** not upstream.

### Document fonts

**Summary:** with document fonts turned off, fonts that a style asks for are still read, and chapter documents share font bytes.

The document lists its embedded fonts without reading them. `koblazeReadFontsFor` reads a listed font when a style names its family. The font manager keeps reconstructed font bytes in a bounded cache, so chapter documents of the same book share them.

**Code:** `koblazeReadFontsFor` in [lvtinydom.h](crengine/include/lvtinydom.h), [document_fonts.cpp](extensions/document_fonts.cpp) and [embedded_font_cache.h](extensions/embedded_font_cache.h).

**Upstream:** not upstream.

### Reports to the host

**Summary:** the engine tells the host about drawn images, lines of text and unsupported formatting, and can take image sources from the host.

The draw buffer reports when an image puts visible ink on the page, and when clipped text or an image uses formatting that Blaze does not support. A resource container can supply an image source, so that the host gives image sizes before it reads the pixels. Tables report when they are drawn.

If the draw buffer asks for them, the formatter reports the place of each drawn line that shows text, after its background and before its glyphs. Kobalt draws its ruled lines there. The report has the final block, the extent of the paragraph without the floats beside the line, the extent of the words, and the baseline or the edge of a vertical column. List markers and lines with only whitespace, including em spaces, are not reported. The report does not change the layout.

**Code:** [lvdrawbuf.h](crengine/include/lvdrawbuf.h), [lvdrawbuf.cpp](crengine/src/lvdrawbuf.cpp), `reportTextLine` in [lvtextfm.cpp](crengine/src/lvtextfm.cpp), `CreateImageSource` in [lvstream.h](crengine/include/lvstream.h), and [lvimg.cpp](crengine/src/lvimg.cpp).

**Upstream:** not upstream.

### CoolReader windows and skins

Kobalt uses its own Qt interface. Blaze omits CoolReader's window and skin files (`crgui.cpp`, `crgui.h`, `crskin.cpp` and `crskin.h`). Kobalt already excluded them from its builds. When importing upstream changes to these files, check whether any changes also apply to shared rendering code.

### Smaller host changes

**Summary:** changes that only Kobalt's reader needs.

- Pages without height, from two forced breaks in a row, can be left out.
- `koblazeRemove` removes every cache file of a document, for Kobalt's debug mode.
- `koblazeIndexed` checks for a compatible file name in the loaded index. The cache tests check the index before and after a rename. The normal open still validates the file.
- The user agent pseudo element `-cr-existing-first-letter` styles a first letter that the book already has, for night mode.
- Cached page lists keep the writing mode, column shift and page spacing fields. `ldomDocument::loadCacheFileContent` asks `CanReuseCachedPages` before it decodes them. A change to Kobalt's rendering policy can change the page record without changing the DOM. Upstream has no column shift or separate rendering policy. Checked by reading the recorded revision.
- `crsetup.h` comes from the build directory.

**Upstream:** not upstream.

## Keeping this file current

Kobalt updates this file in the same change as each Blaze change to inherited code. A new entry goes in the section for its kind, at the place that matches how useful it is likely to be. When checking master, update the revisions and the upstream commit date above and refresh the **Last check** notes. Keep the **Upstream** assessments until Blaze incorporates a newer baseline. At that point, recheck every entry and remove changes shared with that baseline. Also remove an entry when Blaze drops the change. When an entry is offered upstream, the link to the discussion or pull request goes at the end of its section.
