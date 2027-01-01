# Rendering engines

Blaze renders EPUB, FictionBook, plain text and Markdown books. It is a hard fork of KOReader’s CREngine, which grew out of CoolReader. Kobalt maintains the fork in this repository and builds it for Kobo, Android and desktop. See [source provenance and licenses](engines/blaze.md).

## Status

The reader opens books through the [Engine interface](../src/engine/engine.h). The [Blaze adapter](../src/engine/blaze/adapter/) translates reader operations into library calls. The [library](../src/engine/blaze/crengine/) owns the EPUB document, fonts, shaping and page layout. Its file names, build target and XPointer format reflect its CREngine ancestry.

The Rendering engine setting selects how Blaze lays out EPUBs and large [FictionBooks](engines/blaze.md#fictionbook-and-plain-text). Small FictionBooks, plain text and [Markdown](engines/blaze.md#markdown) use whole-book layout.

| Mode | What happens when a book opens |
| --- | --- |
| Hybrid (default) | Blaze opens at the saved passage using chapter layout, then prepares the whole book in the background. The reader adopts the completed layout on a page turn or when you open Navigate. If Navigate is already open, it switches as soon as the layout is ready. Another appearance or a rotation goes back to the chapter, and the whole book follows again. A rotation back to a page size whose layout the whole book kept stays in the whole book. |
| More accurate | Blaze lays out the whole book before it opens. The reader has exact page numbers from the start. |
| Fast (debug override) | Blaze keeps using chapter layout. This exercises reading, search and navigation while whole-book pages are unavailable. |

Some content needs whole-book layout even in chapter mode, including linked footnotes when the reader shows them below the text. See [reader settings](reader/settings.md), [navigation](reader/navigation.md) and [layout validation](validation/layout.md).

## Engine docs

| File | Covers |
| --- | --- |
| [Blaze source and provenance](engines/blaze.md) | The fork, licenses, upstream changes, extensions and cache compatibility |
| [Shared locations](engines/locations.md) | The engine-independent position format and its conversion in Blaze |
| [Page estimate](engines/page-estimate.md) | The page map of chapter mode, its accuracy and cost, and Fast mode behavior |

## Hybrid on Kobo

Most Kobo models use one processor core, including the Clara BW. KOReader’s device table marks only the Elipsa, the Sage, the Elipsa 2E, the Libra Colour and the Clara Colour as multi-core. On one core, the reader window, the engine worker and the whole-book build share that core with each other and with Nickel. A Kobo is about 25 to 40 times slower than the Mac for layout work (see [Cost](engines/page-estimate.md#cost)). Hybrid stays fast on these devices because of the rules below. Keep them when you change Blaze, its adapter or the reading session.

### The reader comes first

- The whole-book build needs three free document slots before starting or resuming. Under pressure it releases the lookup document and retained chapters first. If that still leaves too few slots, it waits. A turn that arrives as the worker finishes keeps priority. The completed document stays private until the next idle check confirms the same viewport and appearance.
- While the whole-book build resolves table of contents entries and sorts chapter positions, it checks for waiting work in small batches. A page turn can use the current chapter while the build is parked. The build then continues where it stopped. If idle work is cancelled, the reader keeps the last complete index.
- Background work runs in short steps and stops when other work waits. The engine worker counts each request from another thread, `engineWorkRequests()` in [engine_worker.h](../src/engine/engine_worker.h). Idle work checks that count between steps. A tap during a page estimate waits for the current 8 KB part. A whole-book build yields at its next stop check. A parsed-book cache step has a 20 ms budget. When saving nodes, Blaze returns to the idle loop after each numbered block. A waiting page turn can run before the next block. Styles, the table of contents and the page map can still take longer than the budget. The final cache flush has no time limit.
- The whole-book build runs on its own thread, but never at the same time as the engine worker. The two threads hand the engine to each other, so the build adds no second busy thread. Any queued engine work parks the build at its next stop check, not only a page turn. The next quiet moment continues the build where it stopped, so no work is lost. If the thread cannot start, the reader keeps using chapters and skips further builds for the same layout. See `FullBuild` in [reader_source.cpp](../src/engine/blaze/adapter/reader_source.cpp).
- The engine worker and the whole-book build have a stack of 8 MiB on every platform, `engineThreadStackBytes` in [engine_worker.h](../src/engine/engine_worker.h). Layout calls itself once for each nested element, and the default stack of a secondary thread differs between platforms: 524 KiB on macOS and the process stack limit on Linux. Blaze also stops creating elements below 56 levels, which keeps the deepest text in reach of search.
- A step that is not needed for the next page waits for idle time. The documents that a turn or an appearance change replaced are destroyed after the neighbour pages, because their teardown can write the parsed-book cache. Once the whole book is ready, the engine writes the parsed-book cache in idle steps. This can start while the chapter is still visible. A turn can adopt the whole book between steps.
- A change of appearance or a rotation goes back to the chapter. After a text or layout edit, [Hybrid engine pagination](reader/settings.md) controls when the whole-book build can start. The same wait applies to a parsed book because its old layout may no longer fit. Neighbour pages and the page estimate continue during the wait. Text and Layout pause a running build while the reader previews changes. Idle cleanup releases a parked build that no longer matches the applied settings.
- A rotation keeps the whole book that was shown. The background build lays out that document for the new page size and does not open the book again, so the document keeps the layout of the old page size as its [alternate layout](reader/viewport.md#layout-reuse-when-rotating). A rotation back then swaps the two layouts in the whole book: the reader does not go back to the chapter and nothing is built. A change of appearance drops the kept document. If the layout of the whole book is above the alternate-layout budget, a rotation back goes to the chapter and lays out the kept document again. The same applies when the kept layout no longer fits, for example after a change of the reading density: the rotation never lays out the whole book itself.
- A next slice that a tap stops keeps the pages that it drew, so the turn does not draw them again.
- Idle time opens the next spine item ahead, or the previous one from the first page of a spine item. It also builds the contents and chapter graph indexes of that item, so the turn into it does not build them. Navigate reuses the prepared page across that boundary if the layout matches and the reader shows nonlinear sections. Hiding those sections can change which page comes next. When Navigate cannot reuse the page, it loads the preview separately so a new jump can cancel it.
- When the whole book is ready, idle time prepares the turn that adopts it. The whole book goes to the page on screen and draws the page after it, with the changed rectangle against the page on screen. It also prepares the page numbers for the table of contents. The turn adopts that layout and collects the hit regions of the displayed links. It checks the source markup of each link. Selecting an unmarked link resolves its destination and checks for a note. A tap that only asks whether the link is a note reads the markup of a destination in another spine item from its file, and lays that item out only when the link looks like a note reference. A close request stops preparation at its next check. If the reader returns to the book, preparation resumes. In two columns the whole book can pair the columns into screens otherwise than the chapter. A turn stays in the chapter if switching would repeat or skip a column. A numbered jump uses the chapter’s page number and switches only if the whole book shows the same spread. A jump to a passage can switch directly. A turn or jump that stays in the chapter keeps its layout, so lookups such as bookmark pages stay valid. They start again when a frame of the whole book reaches the reader. The whole book keeps the chapter files that the Nickel position codec parsed for the chapter, because that cache belongs to the open book. A turn in the chapter moves the page on screen, and the next idle moment prepares again. A backward turn draws its page itself.

### Do each piece of work once

- The text measurements of the page estimate, search and links do not depend on the layout. A new document of the same book takes them over, so an appearance change does not measure the book again.
- A selection that spans chapters reads its text one chapter at a time on the engine worker. To draw a saved highlight, the chapter layout first checks whether the range intersects the page. It checks unfamiliar endpoints against their source chapters and keeps the result for later turns with the same appearance. Only the displayed chapter supplies glyph rectangles and handles.
- The contents place a spine item without a layout at its start, or by its characters. Neither needs a read of its XHTML.
- The contents index computes the local page of each entry once per layout. It reads the entries directly from the document to skip the engine's own pass over them. The contents and chapter graph reuse indexed positions and local pages when converting the entries to book pages. The conversion uses the current page estimate. If the two lists have the same destinations in the same order, the reader converts them once per frame.
- Blaze checks the page ends once per layout. When they are in order, it uses binary search to place contents entries, bookmarks and spine items. Otherwise it uses the engine's linear search. The page estimate reads spine starts directly from the document so they do not take space in the bookmark index.
- A slice ends at a paragraph that starts a page. That includes a paragraph whose source starts with white space that the layout does not show, as in `<p>` followed by a line break. If every page in the later half of the layout starts inside a paragraph, a single column without floats or separate flows can show the slice up to a few pages before the end of the layout. Vertical text shows at most half of it, because the length of a box there depends on everything in the box. As the reader approaches the last visible page, the next slice starts again from the last visible page that starts a paragraph. Without such a page, Kobalt extends the layout from the same start. It never starts a new slice in the middle of a paragraph.
- A place far in a spine item gets one layout from the nearest known slice start to that place. This covers the saved position, a jump, a search result and a change of settings. A chain of short slices repeats its work when it finds no page that starts a paragraph, and can cost more than the layout of the whole book.
- A slice that has to grow keeps its layout when the new end lets in no other block, as in a table that holds a whole chapter.
- When the reader leaves a long slice, Kobalt records a start about every 25 pages in it. A turn back then lays out a part of the slice. After a turn back to the start of a slice, idle time lays out the slice before it.
- Idle preparation requires a restorable layout. The [slice adapter](../src/engine/blaze/adapter/reader_slices.cpp) checks the page start after relocation and keeps the reader’s precise XPointer within that page. It updates the page estimate only after accepting the replacement. If the engine cannot save the layout, a later foreground turn does the work.
- With the whole book laid out, the reader prepares both neighbouring pages once per turn. In chapter mode it checks them again after preparing the next part, because advancing to another slice can drop the prepared pages.
- Blaze resolves the font weight and optical size when the appearance changes. Before drawing, it restores those values because documents and previews share the font manager.
- Dark mode, outline thickness and ruled lines change pixels only. A whole book that is built but not shown yet takes the same change and is not built again.
- An image load draws again only the pages that showed a placeholder. Text pages and pages whose images were loaded before keep their pixels.
- A drawn image keeps its decoded pixels at the size it is drawn, so a page that leaves the page cache does not decode its images again. A new layout of the book keeps them. They use at most a quarter of the memory above the reserve of a whole-book build, or 24 MiB where the free memory cannot be read. An image kept at an old size goes first, then the least recently drawn image of another spine item, then of the spine item being read. Images on bookmarked pages go last. The whole book comes first: its memory checks count these pixels as free and drop as many as it needs, a build keeps no new ones while it runs, and a build that runs out of memory drops them all and tries once more. Releasing the book's images also releases these pixels.
- In dark mode, the reader decides once for each loaded image whether to invert it. A later image load keeps that decision. A placeholder or a failed image gets no decision.
- A deferred image leaves the paper visible and reports its clipped bounds to the reader. Blaze supplies transparent rows at the drawing size to avoid allocating a source-sized placeholder.
- When the native resource server must decode a deferred image, it gives the reader the bitmap in memory. The engine worker checks the dimensions and the CRC-32 of the pixel rows and sends them to the same scaler as a PNG. The resource cache holds at most one source bitmap and releases it when it keeps the scaled copy. A turn can abandon the pending transfer without recording an image failure. A later draw can request it again. A failed transfer stays local to the image until the reader retries it. The retry uses the current publication’s resource index, clears that failure and shows the loading state before requesting the image again. The initial transfer deadline is five seconds. Each manual retry adds five seconds for that image only. A successful decode or a release of the book’s image resources resets the deadline. The local loader and the native client use the same policy. The native server allows an extra 250 ms so the client can report the timeout before the server closes the connection.
- The pass that turns engine pixels into screen pixels has one loop for each combination of dark mode and byte order, so no pixel pays for the choice.
- The whole-book build finds the start of each spine item while it builds, in one walk over the fragments. A page turn does not wait for that later.
- The Nickel position code parses a chapter source once and keeps its text once, with a range for each ID. The reader asks for the place of every page, mostly in the same chapter.
- Search rules out chapters by their runs of text before it searches them.
- The user style sheet is hashed once per change, not on each turn. To find whether a link goes to a note, the reader reads each attribute of the target’s ancestors once, not once for each note keyword.
- Large inputs load on first use. The bundled CJK collection opens when text requests a CJK face. Hyphenation patterns for a language load when text in that language first needs them.

### Start from what is already known

- Before it measures, Hybrid tries the whole book from the parsed-book cache. That needs no parsing and has the real pages. Without a cache file the try ends at once.
- The `page_estimate` record keeps the real pages of each spine item for the settings of chapter mode, so a book that opens again shows its counts at once. After an appearance change, the slices keep the opening slice size, so that the saved record still fits. See [Page estimate](engines/page-estimate.md#saved).
- The engine has room for 16 documents. The whole-book build goes on only while three are free. It drops the kept units first, and without room it waits for a later idle moment.

### Draw a text page in its display format

On little-endian ARM32 with NEON, Blaze can paint a single column of black text on white paper directly into opaque Qt pixels. The first cached page tells the renderer whether to try this for the next page. A new cache also allows an attempt. Only the current draw determines whether it succeeds.

Blaze blends one gray channel and copies it to red, green and blue. In dark mode it inverts the background before blending and inverts the result afterwards. This keeps the rounding at overlapping glyphs the same as a final inversion of the entire page. If a drawing operation needs a scanline, Blaze first restores the whole page to CREngine's pixel format. This includes clipped glyphs, coloured text and images.

For other pages on ARM32 with NEON, the conversion to Qt pixels checks colour in spans of 32 pixels. Even faint colour marks the corresponding tile. The page needs a colour refresh only when the largest and smallest channel values differ by more than ten.

### Repaint only for a visible change

Each refresh costs processor time and an e-ink update. Estimate rounds publish to the session without drawing the page. A round that changes nothing that the reader shows does not refresh it. Once the page fields show numbers, the reader refreshes for them twice at most: when Calculating… changes to an estimate, and when the counts become exact. Other rounds wait for the next page turn.

### Prepare controls before the first page

The reader attaches the Text and Layout controls and the Display and Zen pages of Settings before the first page appears. Other Settings pages are built when needed. Text preset tiles are drawn on a fixed canvas without a sample document. A tile that is drawn in the background gives way when reader work is queued, such as a chapter jump, and is drawn again after that work.

### Nickel needs the processor too

Nickel's event thread runs with idle priority (`SCHED_IDLE`). While Kobalt keeps the processor busy, for example with the whole-book build, that thread gets no time. Never wait for it on a path that the user waits for. [Sync data](sync-data.md#reading-time) explains how the close avoids it.

### Measure as on a device

`KOBALT_KOBO_EMULATION=20` makes each engine job on a desktop take about 20 times as long. The worker sleeps for the added time instead of using the processor. So it shows when work stops and how long a tap waits, but not two threads that compete for one core. Check that on a single-core Kobo. The Book status field of the header and footer shows the progress of the background layout and the last turn time. Diagnostics record each background step as `engine-work-start` and `engine-work-end`, and each panel opening as `panel-open` (see [Release evaluation](release-evaluation.md)).

## Engines and revisions

Blaze was imported from the local `koblaze` revision `6d3946edf08ef69afe19a3c457b88af126ae64aa`. Its upstream base is `koreader/crengine` at `4ce1aed17e9d7852e047e0b9b0bf6a637486fd97`. It also includes later upstream changes, up to the revision that [Bringing in upstream changes](engines/blaze.md#bringing-in-upstream-changes) records. Changes since the import are in Kobalt’s Git history.

Kobalt ships Blaze as its only engine. The design work that preceded Blaze, including a comparison with Crosspoint, is in Git history. The last version of those plans is at commit `203584c2`, in `doc/engines/`.
