# Disposable caches

Caches hold no reading data. Kobalt can always rebuild them, and rebuilding never touches settings, bookmarks, annotations or reading history. Never put saved data in a cache directory.

## Blaze parsed books

- On Kobo in integrated mode, Blaze keeps parsed books in `.adds/kobalt/userdata/.cache/` in Hybrid and Accurate modes. Local providers use this cache by default. Native providers must opt in.
- Beta 8 used `.cache/` and beta 9 used `.cache-blaze/`. Before Blaze first uses the cache after an upgrade to beta 10, Kobalt removes both old caches. It records completion in `.blaze-cache-v1` in the profile root. Later book opens keep the new `.cache/`. If a downgrade recreates `.cache-blaze/`, Kobalt removes it the next time it prepares the cache.
- On Android, the cache is `blaze-documents/` in the app's cache folder. Android can clear it and leaves it out of backups. A book then parses again.
- On PocketBook and Kindle, the cache is `.cache/` in the Kobalt profile.
- Desktop and Kobalt Library on Kobo use the disk cache for FictionBooks opened as chapters. Other local documents on those hosts skip the disk cache. Desktop can [reuse the last book in memory](../reader/opening.md).
- The budget is 128 MiB. The format is engine-specific binary. It is not an interchange or backup format.
- The engine deletes files it does not recognize in the folder.
- Once the reader shows the whole book, Blaze writes the parsed book in idle steps. Closing writes the rest. See [cache step timing](../engines.md#the-reader-comes-first).
- An interrupted save resumes after the completed writes. A change to the document restarts it.
- The cache index keeps access order, also for entries of the same size.

### Converted FictionBooks

A large FB2 or FB2.ZIP can have two independent entries in the same 128 MiB cache. One holds generated chapters, images and the mapping from standalone paragraph positions. The other holds the parsed layout if Blaze built one. Replacing a layout keeps the conversion. Clearing the book removes both. The cache uses the same access order and low-space cutoff for both kinds of entry.

Opening checks the normalized source fingerprint and ZIP integrity before reusing a conversion. The conversion checksum covers the resources and their directory, the full provider-specific digest and the directory format version. Directory version 7 records where paragraphs, headings, epigraphs, quotations and verse appear in each generated chapter. Kobalt rebuilds older conversions with incomplete position maps. The generated markup and layout policy are unchanged. Corrupt conversions are also rebuilt. A book remains readable through its open file descriptor even after eviction. Oversized conversions and images replaced because of memory pressure stay temporary.

## Compatibility keys

Two keys decide whether a cache is reused.

The parsed book and [saved page counts](book-state.md#page-estimate) use the same parser format for a given input. `src/engine/blaze/adapter/document_cache.h` defines separate formats for EPUB, Markdown, FictionBook and plain text. A change to one importer leaves the others valid.

- The checksum also holds the beta 7 policy token from `cmake/cache-policy.cmake` and the requested DOM version.
- Dependency revisions, build recipes and patch checksums do not change it.
- Review upstream and local patches before calling an update compatible.
- Bump each affected format when parser or preprocessing changes make its cached DOM unsafe to reuse. Review all four formats for shared changes. The book is then parsed again on its next opening.
- CREngine also rejects incompatible engine formats. Density, user CSS and bold-reading variants keep their own checks.

Providers inherit the parser format of the resources they supply. A Kobo module can export `uint32_t kobalt_provider_cache_version_v1(void)` with C linkage. Kobalt reads it at registration. Omitting the export or returning zero keeps the shared keys. A positive value adds the provider ID and that value to the cache keys. Increment it only when the provider changes the meaning of its output in a way that the existing keys cannot detect.

The provider key applies to retained documents, parsed books, saved page counts and main text boundaries. The book fingerprint for reading progress and sync stays the same. A version never grants access or enables persistent caching for a provider that otherwise skips it.

To control parsed-book storage, export `uint32_t kobalt_provider_disk_cache_v1(void)` with C linkage. Omit the export or return `KOBALT_DISK_CACHE_DEFAULT` for the default above. Return `KOBALT_DISK_CACHE_ENABLE` to allow storage or `KOBALT_DISK_CACHE_DISABLE` to skip reads and writes. Unknown values disable storage.

Enable storage only if the file and cache version identify stable content and the provider permits parsed text to remain on disk. Disabling storage or losing access does not erase existing entries. Kobalt checks authorization on every Nickel opening and reads text through the current provider before it reuses a saved or retained document.

The rendering policy is `rendering_version` in `cmake/cache-policy.cmake`, plus the names and contents of the bundled XML and packed hyphenation patterns.

RC2 uses rendering version 90. RC1 used 51, and development builds used 52 through 64. Changes to justification, font fallback, writing modes, SVG dimensions, table layout and language-specific hyphenation can all change page breaks. The new policy also invalidates saved page estimates and text sample previews. It leaves parser formats, FictionBook conversions, book fingerprints and reading data unchanged.

- Bump `rendering_version` for shaping or layout changes not covered by CREngine's formatting version. Keep version 100 reserved for the final 1.0 release.
- A cache with an older or missing policy keeps its parsed DOM and Kobalt markers. Blaze skips the old page list before decoding it, so it can still open a parsed book whose pages lack a column shift. It rebuilds styles and pagination once. Saving records the current policy.
- The optional `kobalt.shaping.text.250000` property stores the bounded text count used to choose fast shaping. A cache without it computes the count once.
- The optional `kobalt.body.font.urem256.v2` property stores the size of the book's body text in 256ths of the default font, for Normalize body text size. Only a document opened with the rule on writes it. If a CSS media query checks the viewport size or orientation, Kobalt skips both this property and the whole-book checkpoint so a rotation can change the result. A cache without it measures the size once, which needs one extra style pass. Zero means that the part of the book in the cache has no body size. The earlier unversioned measurement included special blocks such as lists and quotations. Kobalt ignores it and keeps the parsed book.
- The render context also includes the side allowance each paragraph can use for hanging punctuation and glyph overflow. Two columns with hanging punctuation have a larger allowance. A layout with a different allowance is laid out again.
- Bold Reading has its own layout version in the render context and [saved page counts](book-state.md#page-estimate). Older layouts could repeat words after a styled first line. Only Bold Reading layouts need recalculating for this change. The parsed book stays available.

EPUB parser format changes:

| Format | Added |
| --- | --- |
| 6 | Source line boxes and widow and orphan gap markers, for `vertical_justification` |
| 7 | Paragraph spacing and indent markers, for `paragraph_spacing` and `paragraph_indent` |
| 10 | Paragraph markers for containers with zero-width borders |
| 11 | Embedded font size limit |
| 12 | Writing-mode state in computed styles |
| 15 | Flex declarations and computed styles |
| 16 | Chapter fragments and navigation records for DTBook chapters, manifest fallbacks and illustrated labels |
| 17 | Publication paths for printed pages and stored EPUB landmarks |
| 18 | Raw `style` and `script` element parsing |
| 19 | The `object-fit` value in computed styles |
| 20 | Markers for paragraphs eligible for custom spacing |
| 21 | Supplementary characters decoded from UTF-16 XHTML, and both values of computed corner radii |
| 22 | Markers for opening paragraphs after chapter, section and scene breaks |
| 23 | The book's computed line height in stored styles, for text inside floats |
| 24 | Leading image markers that omit body padding before a forced page break |
| 25 | Separate EPUB head stylesheets in source order, with their media conditions |
| 26 | Prose and paragraph markers inside chapter wrappers such as Vellum's `element-with-heading` |
| 27 | Same EPUB contents as 26, stored by some builds under a shared key |
| 28 | Tabs after XML names, quoted greater-than signs in attributes and Windows-1252 text |
| 29 | Spine and image alternatives, repeated chapter links, SVG styles, metadata direction, text decorations and AVIF and JPEG XL dimensions |
| 30 | Object fallback text, detected UTF-16 byte order, mixed-case data URLs, legacy OPF metadata, chapter retry markers and corrected links to shared alternatives |

Earlier caches can omit whole elements or store incorrect text. The index does not identify which books contain these inputs. Kobalt reparses those EPUBs and rebuilds page counts on the next open. The publication fingerprint and saved reading data stay the same.

On opening an older parsed cache, Kobalt updates the optional Gutenberg page-note markers to version 2. Lists and block quotes can continue a labeled note. Source text, IDs and positions do not change.

FictionBook and compressed FictionBook share format 9. Earlier versions lack the layout marks for repeated and adjacent headings and need a fresh parse and page count. Plain text uses format 11 to preserve literal backslashes, separators, trailing hyphens and opening lines. Both formats reset automatic hyphenation for unstyled text. The [document fingerprint](book-state.md) covers the format and the normalized UTF-8 source.

Markdown format 7 records the generated HTML size for memory checks on reopening. It stores a named document fragment for headings and saved source positions. Only the current Markdown format is accepted.

## Word counts and chapters

- Chapter indices are rebuilt from the parsed TOC for each layout. The 10,000-entry chapter limit changes no format.
- Each chapter count includes its starting word offset in the source. The offset is stored only when the chapter does not start where the previous counted chapter ends. An uncounted chapter has no offset and stores none. Kobalt recounts older records from the parsed document.
- Standalone FictionBooks use a separate word count key in [reader_word_counts.cpp](../../src/engine/blaze/adapter/reader_word_counts.cpp). Older counts could assign words to the preceding chapter after a quick close and reopen. Kobalt recounts from the cached book and keeps its layout.
- Cached word counts are JSON of at most 512 KiB, measured by encoded size. Larger counts stay in memory only.
- Stored counts with a different number or order of chapter positions are rejected and counted again.
- Decorative page-spacing records keep prose-gap boundaries and the opening prefix for cache reopening and layout snapshots. A change to them needs a review of both the parser format and the rendering policy.

## Layout snapshots in memory

- An open book can keep one layout for another viewport in memory: node geometry, styles and page boundaries. It shares the DOM and resources. It holds no second engine and no page images.
- Each snapshot has a 4 MiB budget. A swap can hold two for a moment. Larger layouts and DOM changes use normal pagination.
- A snapshot is reused only when the viewport size, column count, column spacing and side allowance match. Typography, layout, user CSS and density changes discard it.
- Closing the book or releasing an idle book discards it. Snapshots never cross document lifetimes. The font manager refuses a different font set while documents are open.
- Snapshots add no disk variants. The disk cache still stores the latest layout.
- Parked chapter layouts release their page images.

## Sleep-screen backdrops

`cache/sleep-screen.png` is the Kobo power-screen backdrop.

- It is saved when a Kobalt book closes or finishes its last USB save. The status tile is drawn later, at sleep or power-off, in the style chosen then.
- The file is replaced atomically. It is at most 20 MiB and 4,194,304 pixels. PNG compression is lossless, zlib level 1.
- PNG metadata version 1 holds the last-read token, mode, orientation, progress, percentage, remaining-time text, theme and a dimming flag.
- Optional metadata: title, author, chapter, reading font, greeting, cover bounds, design, `private_book` (default false) and `percent_tenths`, the progress in tenths of a percent when Progress percentages shows one decimal (absent otherwise; older builds ignore it). A private snapshot holds only an anonymous backdrop and statistics.
- Images without a percentage still load. Styles that show it then leave it out.

`cache/sleep-screen.json` replaces the PNG when Kobo's native `N3_FULL` cover supplied the book cover.

- It has version 1, kind `native-cover`, and is at most 16 KiB.
- It holds the same display metadata and token, the viewport size, and the cover's path, size and modification time.
- Saving checks the cover again without decoding it. If the cover is missing at save time, the PNG is saved instead.
- Loading checks the cover again, limits it to 20 MiB and 4,194,304 pixels, fits it to the saved viewport and flattens transparency on white.
- A present reference wins over a PNG. A missing, changed or damaged reference shows Kobo's built-in screen, never an older PNG.
- Saving either form deletes the other.

Both forms:

- The last-read token comes from a separate read-only database connection, so it sees committed data.
- Encoding and deletion run on their own worker. For one path, the newest request replaces queued work.
- Standby, USB export and power-off wait for pending snapshot work.
- Home sleep checks the last-read token, and rejects ties, before it uses a backdrop. Native references are checked again before reuse from memory.
- Opening a book or losing authorization clears the backdrop in memory and deletes both files.

## Other caches

`cache/last-book.json` names the last book shown, by `book` identity and `path`.

- Kobalt writes it in the background when a book shows. It reads it after Nickel starts, to prepare that book. See [Opening books](../reader/opening.md).
- A missing, unreadable or outdated file only means no book is prepared.

`cache/previews/` holds the preview tiles of the All presets grid and Text for new books.

- Each tile is PNG data in a `.preview` file. Kobo does not import that extension.
- The file name is a SHA-256 of the store version `kobalt-preview-1` and everything that decides the pixels: the text sample request and the font inputs, which include the rendering policy.
- The reader draws each tile at 680 by 480 pixels at 300 PPI, without a book. The grid scales and colors it. The sample text is part of the key, so the grid caches previews with and without a heading separately.
- A saved preset's tile is drawn when it is saved. An example's tile is drawn the first time a grid needs it.
- Grey tiles are 8-bit palette PNG. Other tiles are RGBA PNG. Both use zlib level 1.
- Files are replaced atomically. Each is at most 1 MiB and 2,097,152 pixels. The folder is at most 4 MiB. The oldest files go first, never the file just written.
- A damaged, oversized or unreadable file counts as a miss and is drawn again.
- Reads and writes run in order on one worker, never on the GUI thread.
- Bump `kobalt-preview-1` when the file contents change incompatibly. Old files then never match, and the size limit removes them.
- Eviction only deletes regular files with a 64-character lowercase hex name and the `.preview` extension.

On PocketBook, Recent books stores thumbnails from EPUBs in `cache/previews/recent-covers/`. This folder uses the preview file format and has its own 4 MiB limit. The key includes the book’s path, file size and modification time. The background worker checks PocketBook’s thumbnail first, then the cached thumbnail. It opens the EPUB only if both checks fail.

Kobo cleanup of older `.png` previews:

- At Kobo startup, Kobalt deletes regular `.png` files directly in `cache/previews/`, including hidden ones. Other files, folders and symbolic links stay.
- Cleanup opens each folder without following symbolic links and works relative to that open folder. A later rename or link swap cannot redirect it.
- A `png-migration` marker records pending deletion, pending library scan or done. The pending state is saved before deleting.
- After deletion, Kobalt asks Nickel for its normal library scan, once Nickel has finished starting. Nickel removes the missing books. Its `doneProcessing` signal marks the migration done.
- A failed deletion, a missing scan API or an interrupted scan leaves the migration pending for the next startup.
- An unreadable or malformed marker stops the migration without deleting files.
- Profiles without old PNGs finish without a scan. Other hosts finish after the file cleanup.

The old `reopen-layout.json` file in the profile root or under `cache/` is retired. It was a version-1 cache of whole-book inspection results. Kobalt no longer reads or writes it. Existing files hold no reading data.
