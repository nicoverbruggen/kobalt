# Blaze source and provenance

Blaze is Kobalt’s rendering engine, a hard fork of KOReader’s CREngine. Kobalt maintains it in `src/engine/blaze`. It is an ordinary source directory, not a submodule or a link to another checkout. Desktop, Kobo and Android builds use this directory. Kobalt’s adapter lives in `src/engine/blaze/adapter`; the imported library retains its upstream directory structure beside it. Engine objects stay in each platform build directory; the shared dependency cache supplies the external libraries.

The initial import is the library portion of the local koblaze fork at `6d3946edf08ef69afe19a3c457b88af126ae64aa`, based on `koreader/crengine` commit `4ce1aed17e9d7852e047e0b9b0bf6a637486fd97`. These are the same source bytes used by the preceding Mac and Qt5 test builds. The original checkout and its Git history remain separate and unchanged. The import copies source files, not Git history.

The import holds the library sources and headers, the image scaler, the default style sheets and the license notices. It leaves out the CoolReader applications and their packaging, the bundled third-party libraries that Kobalt does not build, and the upstream lint setup, test scripts and development notes. Kobalt supplies its enabled third-party libraries through `dependencies/`. Kobalt configures `src/engine/blaze/CMakeLists.txt` with `AUTO=OFF`. It builds the imported source and Blaze extensions into the same library.

The engine knows a fixed list of hyphenation pattern names. `src/engine/blaze/data/hyphenation-patterns.txt` holds that list. Kobalt ships the pattern files listed there from `assets/hyph`. The Croatian patterns remain the edition listed in [the asset notices](../../assets/notices/Hyphenation-patterns). The header of upstream's regenerated edition (`5c7c6e0`) says that permission for that edition still needs confirmation.

Preserve the GPLv2 notice in `src/engine/blaze/README.TXT`, the license text in `src/engine/blaze/COPYING`, the image-scaler license, and the copyright headers. Keep self-contained Blaze code in `extensions/`. Edit the inherited files where the parser, formatter or font manager needs to call it. The former `dependencies/crengine-patches.txt` series and its patch files are retained in Git history. Their changes are integrated into this source; builds do not apply a second engine patch stack.

## Justified paragraphs

Basic, the default, uses CREngine to fill one line at a time. When the next word almost fits, the formatter can leave wide gaps between the words already on the line. Smart borrows the idea of comparing sequences of breaks across a paragraph from TeX’s Knuth–Plass algorithm. To limit the work during pagination, Blaze searches near the breaks CREngine would choose. That can miss the best layout.

### What changed after testing

The cheapest layout can fail a spacing check even when the next choice improves the paragraph. Blaze keeps four alternatives per break so it can try another. A six-pixel increase is more conspicuous in a four-pixel space than in a twelve-pixel space, so both search passes measure stretch relative to the natural width of the spaces on each line.

Scoring the paragraph as a whole could hide a single line with much wider gaps. Blaze therefore checks the worst line separately. We also found that requiring the original line count could preserve a short final line even when a few pixels of tightening would let the paragraph fit on one fewer line.

Rejecting every additional jump in spacing between adjacent lines could also leave several lines too loose. In a passage from *The War of the Worlds* set in 32 px Libron across 976 px with hyphenation off, allowing one extra jump and tightening one line by two pixels reduced the number of loose lines from three to one.

In blind comparisons of selected English passages, one reader usually preferred limited tightening. Two other changes lost their separate comparisons against that layout. One penalized short final lines more broadly. The other rewarded breaks after sentence punctuation. Blaze keeps the checks for very short endings and gives punctuation no extra weight.

### How Blaze chooses breaks

1. The first pass reuses measured widths and keeps the original line count. It considers nearby whole words and, when automatic hyphenation is enabled, the formatter’s dictionary breaks. It cubes relative stretch so a few very wide gaps cost more than several small adjustments. A lone word leaves space at the margin and contributes no gaps to the spacing statistics.
2. If a line still needs more than twice the natural space width on average, Blaze widens the search and also tries one fewer line. Each space at least four pixels wide can give up one pixel. The total allowance per line grows with the font size from three to six pixels.
3. The second pass must reduce the number of loose or very loose lines and make spacing more consistent. It also checks the widest gaps, hyphens and final line. Blaze prefers layouts that add no abrupt spacing changes between adjacent lines. Only when none qualifies does it consider alternatives with a penalty for each extra jump.

With debug mode enabled, readers can compare **Basic** and **Smart** under [Justification mode](../reader/typography.md#justification-mode). Smart keeps the ordinary breaks when it finds no improvement. Unsupported paragraphs use Basic.

See [paragraph scoring and search limits](../../src/engine/blaze/UPSTREAM.md#paragraph-breaks-for-justified-prose) and [reader controls](../reader/typography.md).

## FictionBook and plain text

The [Library](../reader/library.md#fictionbook-and-plain-text) streams FB2 or the single FB2 member of an FB2.ZIP archive. The ZIP reader checks the CRC. The provider normalizes Windows-1251 to UTF-8 before hashing and parsing. A shelf scan retains metadata and a bounded cover.

Small FictionBooks and TXT share one validated stream with Blaze. Their source and estimated layout must fit in memory. The text parser treats markup in TXT as literal text. Both parsers use the FB2 stylesheet.

For larger FictionBooks the provider writes sections as XHTML and decodes embedded images into a temporary file. The [document cache](../storage/caches.md#blaze-parsed-books) can keep the conversion for later opens. Long chapters split between blocks, with separate continuations for long plain paragraphs. The resource factory keeps the descriptor open until the last reader releases it. Blaze uses the EPUB spine, Contents and chapter windows. The source fingerprint stays the same and generated layouts have a separate cache key. The reader keeps using the standalone parser for older positions when the book fits its budget. If the budget shrinks, the conversion maps standalone paragraphs, headings, epigraphs, quotations and verse to XHTML positions, including inline steps and character offsets for highlights. Opening a saved My Words passage in chapter coordinates requests the chapter representation even after a reading progress reset.

The streaming reader accepts up to 512 MiB of uncompressed input. The generated book can contain up to 4096 spine items and 8192 resources in total. Individual resources must fit the current byte cache, at most 32 MiB.

For standalone FB2 and FB2.ZIP, Blaze hides a plain book heading when the first section repeats it, including through untitled section wrappers. Distinct consecutive parent and child headings share a page when space permits. Untitled sections keep their text and pass their named children up one level in Contents.

## Markdown

The built-in Markdown provider accepts UTF-8 files with the `.md` or `.markdown` suffix, in any case. It supplies one named stream. Blaze reads that stream directly through MD4C, using the GitHub dialect. It parses the generated markup in memory and builds the table of contents from headings. The reader uses one document fragment for bookmarks, highlights and shared positions. Text and Layout previews open the same stream in a separate document at the current position. The filename supplies the title.

The provider rejects empty files, binary control characters and input above the whole-book memory budget. Blaze checks the source again at opening and bounds the generated HTML by the same budget, including when restoring a cached document. Raw HTML appears as text. The importer does not load image sources, neighbouring files or remote resources.

## Flex layout

Blaze runs flex layout when the computed display is `flex` or `inline-flex`. Horizontal text rows support wrapping, grow and shrink factors, flex basis, percentage item widths, length gaps and main-axis alignment. Single-line rows can center, stretch or align items at either end of the cross axis. Inline containers use the inline box formatter and measure the row for an automatic width.

A forward column stacks its children with a row gap and can align them horizontally. A short column with a definite height can center or distribute simple text items vertically. Oversized stacks use ordinary text page breaks. General nested layouts, reverse or wrapping columns, and independent fragmentation of side-by-side items remain outside the prototype. Multi-item rows support nonnegative fixed-length left and right margins. Horizontal auto margins share the line’s remaining space before justification. Block flex rows resolve percentage minimum and maximum item widths against the row’s content width. Inline flex rows still exclude those percentage limits. Multi-item rows exclude percentage margins, nonzero vertical margins and percentage padding. Blaze keeps the feature query `@supports (display: flex)` false.

## Bringing in upstream changes

Blaze tracks the library changes through `koreader/crengine` commit `1243d3359bcacb99f8ed1d57e86b67a1d3ff98c3`. This is the recorded upstream revision. Compare Blaze with this revision, not with upstream `master`, which moves on. Check it out in the worktree's `build/` and only read it:

```bash
git clone https://github.com/koreader/crengine.git build/upstream/crengine
git -C build/upstream/crengine checkout 1243d3359bcacb99f8ed1d57e86b67a1d3ff98c3
```

To bring in newer upstream changes, apply each upstream commit after the recorded revision to `src/engine/blaze` with `git apply -p1 --directory=src/engine/blaze`. Merge a commit that touches a Blaze change by hand, and review cache compatibility ([Cache compatibility](#cache-compatibility)). In the same change, move the recorded revision here and in [UPSTREAM.md](../../src/engine/blaze/UPSTREAM.md), and check the **Upstream:** line of every entry in UPSTREAM.md against the new revision.

In `crengine/`, keep upstream file names, indentation and declaration style. Kobalt’s [.clang-format-ignore](../../.clang-format-ignore) excludes these files. Format the adapter under `adapter/` with Kobalt’s Qt style.

In inherited files, `Blaze:` marks a difference from the recorded KOReader revision. This includes changes carried over from earlier forks. Place the comment beside the code and explain what an upstream update must preserve. Find these comments with `rg -n 'Blaze:' src/engine/blaze/crengine`. Compare against the recorded revision for the full diff.

[UPSTREAM.md](../../src/engine/blaze/UPSTREAM.md) explains every change to inherited code for CREngine maintainers, in this order: speedups, features, bug fixes, hardening and changes for Kobalt's reader. Update it in the same change as the Blaze edit. When an upstream update brings in a change that the file has, remove its entry.

Blaze keeps its cancellation and pause callbacks and its chapter-window selection in `src/engine/blaze/extensions/`. They compile into the engine library and use the declarations in `crengine/include/koblaze.h`. The EPUB import loop still decides when parsing can stop and inserts an empty fragment for each skipped spine item so saved positions keep their fragment indices.

The document methods in [chapter_layout.cpp](../../src/engine/blaze/extensions/chapter_layout.cpp) select the blocks in a chapter slice and save and restore their layout. They use the existing private document state. The inherited block renderer calls `koblazeEnterBlock` when it reaches a block. The same file holds the view and document methods for swapping alternate layouts. [Page spacing](../../src/engine/blaze/extensions/page_spacing.cpp) classifies the lines that may move, records their gaps after page splitting, and maps between displayed and source coordinates. The renderer supplies the current float and initial-letter positions. The page splitter owns the serialized fields.

Each font face owns a word cache. The [cache](../../src/engine/blaze/extensions/word_cache.cpp) stores shaped words and kerning by language. The [fast shaping methods](../../src/engine/blaze/extensions/fast_shaping.inc) compile with `lvfntman.cpp` because CREngine defines its FreeType face inside that file. Its measurement loop selects the shaping path and checks sampled widths and flags against HarfBuzz. A face that lacks the full set of supported Japanese ranges can pass a run directly to the next font if none of its characters can produce a glyph. The face clears its caches when font settings change. Shaping overrides live in `extensions/shaping_options.cpp`. The font manager also owns an [embedded font cache](../../src/engine/blaze/extensions/document_fonts.cpp). It shares the bytes between chapter documents of the same book. The font manager still opens the resource, checks its size and registers the font with FreeType. When the last document closes, the font manager shuts down so that storage can be released. The next start reuses the last font discovery and its registration metadata while every candidate font file keeps its path, origin, size and modification time; otherwise it opens the files again.

For a change to text layout, check both the inherited `lvtextfm.cpp` and [Blaze’s vertical formatter](../../src/engine/blaze/extensions/vertical/lvtextfm_vert.cpp). They still compile together because the vertical formatter uses the private formatter class. The [vertical box painter](../../src/engine/blaze/extensions/vertical/vertical_boxes.cpp) maps borders, fills and background images into screen coordinates. The inherited renderer selects it using the writing mode of the current box and page. Both writing modes use the image sizing, positioning and tiling code in `drawutil.cpp`. Vertical pages supply their painted rectangle and clip on all four sides. Bold Reading and ordinary text use the same [font variation settings](../../src/engine/blaze/extensions/font_selection.cpp). Changes to block layout or the DOM also need testing with a chapter window and a complete document. Use the [layout regressions](../validation/layout.md) to compare them.

When horizontal Thai text has no legal line break, Blaze keeps a leading vowel with the next consonant and keeps attached vowels and marks with their base. It uses break opportunities supplied by the book, including zero-width spaces. Without Thai word segmentation, emergency wrapping can still split words.

The CSS parser keeps the selector grammar and cascade order. The [ancestor filter](../../src/engine/blaze/extensions/css_ancestors.cpp) records the requirements of a parsed selector and checks ancestor element names and classes before a full match. Active stylesheets also index universal selectors that require a class or ID. The index accepts both the stored ID and the original ID from the chapter. The matcher merges the candidates in cascade order.

The EPUB importer resolves manifest fallback chains before building chapter fragments. If a chapter fails to parse, the importer tries other candidates in the chain. Static alternatives come first. Skipped chapters keep the metadata-based choice until their content is loaded. Saved positions use the original spine slot. Page lists use CREngine’s existing NCX and EPUB navigation parsers. Chapter windows retain the target ID for a printed page outside the loaded chapter. The reader resolves it when the page is selected.

Blaze uses libwebp for still images and for the first composited frame of an animation. Layout reads the WebP header. A still-image decoder can produce a smaller raster when the drawing destination accepts one. FreeType uses Brotli for WOFF2. The embedded font cache retains reconstructed single-face fonts so other sizes and chapter windows can share them. Font collections use FreeType’s collection handling.

Blaze and the Library share the AVIF and JPEG XL decoders. They read at most 1 MiB to find the image size. Blaze decodes pixels only when it draws the page, cover or image preview. It accepts files up to 32 MiB and images up to 16,777,216 pixels. libavif uses libaom for AV1. libjxl decodes both the raw codestream and the container format. Both decoders use one thread and stop after the first frame.

## Memory for large books

CREngine keeps the element and layout records of a document in memory up to a limit for each kind of record. When a book needs more, CREngine drops records and reads them back from the parsed-book cache when it needs them. A lookup from the document root and a page draw both visit every spine item of a whole book. In a book over the limit, each one then reads and inflates most of the dropped records again.

CREngine's own limits hold about 75,000 elements. Blaze multiplies them with `setStorageMaxUncompressedSizeFactor` each time it creates a document. `setUnpackedStorageLimit()` in [`engine_document.cpp`](../../src/engine/blaze/adapter/engine_document.cpp) picks the factor once, from `MemTotal` in `/proc/meminfo`.

| Memory of the device | Factor | Elements that fit, about | Most memory for records |
| --- | --- | --- | --- |
| More than 400 MiB, or not known | 4 | 275,000 | 55 MiB |
| 400 MiB or less | 2 | 150,000 | 28 MiB |

A book over the limit of its factor still turns pages fast. The document keeps the top and bottom of each spine item, 8 bytes for each, and a lookup or a draw starts at the right one ([`child_rows.cpp`](../../src/engine/blaze/extensions/child_rows.cpp)). On a Mac, a page turn in a generated book of 400,000 elements took 3 ms anywhere in the book, against 7 to 27 ms without these rows. The whole-book layout of such a book is still slow, because the layout itself writes every record.

A book uses only the memory that its records need, so the factor costs nothing in a book that was under the old limits. The factor is a limit on memory, not a format: it changes no cache and no page.

Measured on a Kobo Clara BW (438 MiB) with a complete Shakespeare of 257,000 elements, laid out as a whole book: a page turn took about 600 ms with CREngine's limits and about 40 ms at factor 4. The whole-book layout took about 340 s and 90 to 130 s. Nickel's process used 34 MB more memory after reading, and 135 MB stayed available. Factor 2 was not measured on a device. A generated book of 600,000 elements at factor 8 left less than 10 MB available on that Kobo.

Laying out a whole book also fills the word and glyph caches of each font face. Blaze clears them when the layout of a whole book ends, because reading needs only the words of the pages near the reader. On the Mac that frees 7 MB for a novel and 19 MB for the Shakespeare, and the first page drawn afterwards takes about a millisecond. The caches belong to the font faces, not to a document, so the whole-book build in Hybrid also empties what the chapters filled. A chapter layout or a preview does not clear them. Each face keeps its fast shaping verdicts across the clear, so pages draw with the shaping that laid them out.

A book over the limit is slow in the same way. The fix for such a book is to stop the lookups and the page draw from visiting every spine item, not a larger factor.

## Cache compatibility

The [EPUB parser format](../storage/caches.md#compatibility-keys) requires a fresh parse because cached chapters can lack fallback text for objects or contain incorrectly decoded UTF-16. Repagination alone cannot recover missing text. The [rendering policy](../../cmake/cache-policy.cmake) also rebuilds page starts across formats. An inherited odd-pixel indent can change the width of a table cell and move a page break even in a FictionBook or Markdown document whose parsed text is still valid. Restoring padding in cells with hanging indents can change line breaks. A full-page table can leave an extra page in a cached layout. Saved page lists do not identify these tables, so the reader repaginates all books while retaining compatible parsed documents.

The style reader accepts earlier records without the optional paint fields. Bookmarks and annotations keep their saved positions.

EPUB, FictionBook, plain text and Markdown have [separate parser formats](../storage/caches.md#compatibility-keys). The Markdown key covers the format and normalized UTF-8 source. A source change invalidates the parsed document and its page counts.

Parsed-book format 16 added DTBook chapters, manifest fallbacks and illustrated labels. Format 17 rebuilds earlier caches so printed pages have publication paths and EPUB landmarks are available. Format 18 comes with the upstream fix for raw `style` and `script` elements, which changes the parsed DOM of some books. Format 19 adds `object-fit` to stored styles.

Moving the same source into this repository does not change parsed-book or rendering cache formats. Later parser, preprocessing, shaping or layout changes must follow [Storage compatibility](../storage.md).

The retired chapter page counter and its transient package XML cache are removed. Chapter navigation retains its bounded document cache. Parsing the same package, navigation and NCX input without that XML cache does not change parsed-book content or layout, so this cleanup retains the cache formats and rendering version.

Current-page formatting warnings preserve the requested writing mode separately from rendering fallback. Computed style hashing, equality and serialization include that diagnostic state. Parsed-book format 12 rejects older style records. The rendering version stays unchanged because the fallback geometry and pixels stay the same. The draw buffer records unsupported style only when clipped text or an image is drawn, including generated content and page notes.
