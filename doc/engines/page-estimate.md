# Page estimate

In chapter mode only the slice on the screen has a layout. The rough page number, the page total, the saved percent and the value for Nickel come from a page map of the whole book ([page_estimate.h](../../src/publication/page_estimate.h)). Hybrid uses the map until the whole-book layout is ready. Fast uses it all the time. See [Rendering engines](../engines.md) for the modes.

## Algorithm

1. Measure. `PageEstimateMeasurer` reads the XHTML of each spine item once, in parts of 8 KB. For each block it keeps the width of its text in units of the font size, its kind (prose, verse line, table cell, heading, image or rule), its indent, and the quotations, list items and table rows that start before it. The text after a line break is a verse line. The result does not depend on the font size or the page.
2. Count. For one page, `pageEstimateFeatures` counts the lines of each kind of block: the width of the text divided by the width of the line, rounded up. It also counts paragraphs, quotations, list items, table rows, images, and the parts that start on a new page. This is arithmetic only.
3. Weigh. A linear model gives the lines of a part from these counts. Its reference weights were fitted on whole spine items of 22 Standard Ebooks. A heading line counts as about five lines, because headings have large margins. A table row adds about two and a half lines. A part that starts on a new page adds a little less than half a page, which is the empty end of its last page.
4. Correct. Each slice or spine item that gets a layout gives its real page count. The map fits the weights again with these observations, by weighted least squares that is drawn towards the reference weights.
   - One observation does not change the estimate much. Many observations of one kind of text move the weights to that book.
   - An observed part counts with its real pages. When every spine item has a layout, the map is exact.
   - A slice gives the characters that it really holds, also when its layout was made longer to end on a page that starts a block. A long slice counts as parts of about 25 pages.
   - A slice can overlap one that was read before. It then adds only the pages without a count, and a part splits where a later slice starts. The pages of a part never change.
   - A unit of several short spine items gives the pages of each spine item. The spine item that is opened ahead adds its pages to the same map. A stopped layout gives nothing.
   - A change of settings that changes the pages forgets the observations. Dark mode, the text colors and the outline thickness keep them.
5. Show. The page number is the pages before its spine item, plus the pages before its slice in the spine item, plus the page in the slice, plus one.
   - Spine items and slices with a layout count with their real pages, the others with the estimate. Only the stretches of a spine item without a layout add the empty ends of their slices.
   - A spine item without text, images or rules counts no pages in the estimate, as in a layout.
   - When everything before the page had a layout, the page number is the real page. The last page of a book read from the start is the real total.
   - Every layout counts once, also the one at the open and the layout of a spine item without text, such as a cover image.
6. Hold. The map changes when a spine item before the page gets its real pages later, for example after a jump.
   - The page number takes such a change at the next jump or the next start of a spine item, not while the user turns forward inside a spine item.
   - A forward turn adds one page, also past a spine item without pages. At the start of a spine item the number can move up to the map. It moves down only at a jump.
   - Chapter mode keeps the first complete estimate until every spine item has its real pages. Observations do not change the numbers until then. The page number stays inside the estimated pages of its spine item, and the total does not move. A spine item with more real pages than its estimate repeats its last number. When the whole book is counted, the numbers start again from the real pages.
   - The page on the screen can move into a slice that starts at another character. It keeps its number, and the next turn counts from it.
   - A turn that passes text without a layout, such as slices without a page, counts as a start too.
   - The total takes changes at once, but is never smaller than the page number.

## Display

- The book page fields of the header and footer use the page map. Without a saved map, until every spine item is measured or counted, these fields show Calculating… and the book percentage uses the bytes and characters before the page. A slice uses the first visible character when available so preparing a longer slice cannot change the percentage on the same text.
- When the map is complete, it gives the first page estimate without a turn. Hybrid then publishes the exact page and main-text limits from the prepared whole-book layout before the reader adopts it.
- In Hybrid, the chapter fields can use a spine item's count when its pages cover the chapter from the contents. When the estimate cannot establish that range, a visible chapter page field requests the whole-book layout and shows Calculating… until it finishes. The request respects the [Hybrid engine pagination](../reader/settings.md) wait after a layout change. The prepared layout supplies the exact chapter count, including chapters that span several spine items or share a spine item.
- Fast uses the spine item for its chapter fields.

## When measuring runs

- Measuring runs on the engine worker after the pages beside the current page, in the idle time after a turn.
- Before the user reads, Hybrid first tries the whole book from the parsed-book cache, which has the real pages. Measuring starts when there is no cache file.
- For a local EPUB, Hybrid can reuse the chapter bytes read during measurement. The resource cache keeps the compressed input for deflated HTML and XHTML chapters when it fits in one 64 KiB block and the cache budget allows it. The whole-book worker checks the file identity, local header and every compressed byte before sharing the decoded chapter. Other chapters load normally. Blaze still applies styles and lays out each page independently of the estimate.
- A change of appearance keeps the measurements, because they do not depend on the layout.
- It takes at most 32 parts in one idle time and stops when the user asks for another page.
- Until a spine item is measured, its pages come from its size in bytes and the pages per byte of the measured spine items.
- The worker publishes completed batches to the session without repainting the reading page. An open contents list updates its page labels in place.

## Fast mode

- Chapter mode keeps one immediate spare unit beside the current document and a bounded cache of previously visited units.
  - At the first page of a unit, cancellable background work prepares the previous unit through its last page. At the end of a unit it prepares the next one.
  - Crossing a unit boundary keeps the departed document in the spare slot, so immediate reverse turns can reuse it.
  - The cache checks layout settings, viewport, stylesheet and slice size before reuse. A tap that arrives before preparation finishes can still pay the cold load cost.
- Fast keeps slice-local page indices for painting, selection and bookmark marks. `pagesOf()` returns -1 for a position outside the loaded slice. Display labels use `bookPages()` instead, with an estimated whole-book page or a pending value.
- A contents entry at the start of a spine item needs no read of its XHTML. An entry in the loaded spine item, outside the slice, counts from the characters of that spine item.
- Highlight end labels use the preceding visible character because the saved end is exclusive. Saved lists keep their anchors and stay navigable while page labels are pending.
- Reading activity and time-left calculations use whole-book progress. Fast pace observations use source positions, so repeated frames do not count as turns.
- The same chunked XHTML measurement counts source words for the whole book. To split that count by chapter, Fast reads up to 256 consecutive destinations in the same spine item per XHTML scan. This includes the loaded item because its layout can cover only part of the text.
- Fast uses these counts for chapter bars and time estimates after measurement finishes. CSS-hidden source text can make them differ from Accurate's styled-document counts. Fast does not write them into Accurate's word-count cache.
- Links load their target unit on demand. Missing-target classification checks the target chapter for the requested ID. Unmarked legacy notes keep the accepted guessed kind.
- One [open book](../../src/engine/blaze/adapter/reader_source.h) shares up to 512 KiB of folded search text and 4096 measured positions across chapter, preview and whole-book layouts. Each position keeps its text fraction and preceding word count together. A preview maps its local fragment to the original spine occurrence, including when several items name the same file. Older FictionBook bookmarks map to generated XHTML before lookup. Failed reads leave the affected entries available for retry. Each layout keeps its own page observations and resource access.
- Search loads matching units with cancellation and keeps the unit origin in its cursor across background replacement.

## Measured accuracy

Measured with `kobalt-page-estimate-tests <folder>` on the 22 Standard Ebooks, at 1264 by 1680 pixels, a 44 pixel font, 150 percent line spacing and 80 pixel margins. The real pages come from a whole-book layout. For each spine item after the reading position, the start page was compared with its real start. The model used weights fitted on the other 21 books, so that no book was in its own fit. Only spine items before the reading position had a layout.

| Read | Method | Mean of largest error | Largest error | Mean error of the total | Largest error of the total |
|---|---|---|---|---|---|
| Nothing | Page map | 0.68 % | 2.29 % | 3.5 % | 15.1 % |
| 1 % | Bytes of the spine item on the screen | 2.48 % | 11.48 % | 11.2 % | 93.3 % |
| 1 % | Page map | 0.66 % | 2.29 % | 3.3 % | 15.1 % |
| 5 % | Bytes | 2.48 % | 11.48 % | 5.6 % | 22.9 % |
| 5 % | Page map | 0.63 % | 2.29 % | 3.2 % | 15.3 % |
| 20 % | Bytes | 2.48 % | 11.48 % | 7.1 % | 30.1 % |
| 20 % | Page map | 0.69 % | 2.29 % | 2.2 % | 15.3 % |
| 50 % | Bytes | 2.12 % | 9.52 % | 6.1 % | 22.1 % |
| 50 % | Page map | 0.49 % | 2.29 % | 1.3 % | 15.3 % |

- The largest errors of the page map are in the poems of T. S. Eliot. One spine item holds almost the whole book, so the survey has nothing to correct with. In chapter mode the slices of that spine item correct it. The survey does not model slices.
- On a six-inch page (1072 by 1448 pixels, a 32 pixel font, 48 pixel margins) with the reference weights, the mean of the largest error was 0.89 % before reading and 0.56 % after half of the book. The weights were fitted at the larger page only.
- On the checked-in Trevelyan's Type Tester, which is not in the fit, the total before any layout is 111 percent of the real one and the largest start error is 1.8 % of the book.
- Real glyph advances of the reading font were tried in place of the fixed table of character widths. With fitted weights they gained almost nothing (0.68 % against 0.70 % for the mean of the largest error). They also need the font on the worker, so the map uses the table.
- A scale of the text weights for each book, from the observed parts with prose, was tried. It lowered the error after a jump but not at the open, and it made the worst total at 5 and 20 % larger. It is not used.

## Chapter mode survey

`kobalt-page-estimate-tests --chapter <book.epub>` reads one book page by page in chapter mode and compares what the reader shows with a whole-book layout, on a six-inch page. It reads forward from the start with the measuring done at the open (`measured`) or never (`unmeasured`), and opens the book at 5, 20 and 50 percent. It prints one CSV row for each checkpoint. The comment above `chapterSurvey()` in `tests/unit/publication/page_estimate.cpp` lists the fields. Run it once per book with `QT_QPA_PLATFORM=offscreen` and collect the rows.

On 203 books of a private library (2026-11-12, before chapter mode kept the first estimate; a spine item with more real pages than its kept estimate now repeats its last number):

- Read forward, the page number never kept or lost its value on a forward turn, in both modes.
- At the last page, the page, the total and the real total were the same, and the total was not estimated, in every book.
- No total was shown before the map was complete. Measuring a whole book took a median 26 ms and at most 174 ms on the Mac.

Errors in percent of the real total, as median / 90th percentile / worst. The position error is that of the page number, or of the percent where no page number is shown.

| Checkpoint | Total error | Position error |
|---|---|---|
| Unmeasured open | not shown | 0.22 / 0.43 / 2.22 |
| Measured open | 2.7 / 10.6 / 50.7 | 0 / 0 / 0 |
| Measured, 5 % | 1.4 / 4.2 / 16.6 | 0 / 0 / 0 |
| Measured, 20 % | 0.7 / 2.2 / 16.6 | 0 / 0 / 0 |
| Measured, 50 % | 0.4 / 1.2 / 14.0 | 0 / 0 / 0 |
| Measured, 100 % | 0 / 0 / 0 | 0 / 0 / 0 |
| Jump to 20 %, measured | 2.0 / 7.7 / 27.1 | 0.42 / 1.28 / 6.24 |
| Jump to 50 %, measured | 1.9 / 7.7 / 43.0 | 1.02 / 3.49 / 23.95 |
| Jump to 50 %, unmeasured | not shown | 0.48 / 2.01 / 6.84 |

## Cost

On the Mac, measuring a whole book took 3 to 299 ms. One part of 8 KB took at most 0.4 ms, with one outlier of 1.5 ms. An observation, with the new fit and the new map, took at most 0.2 ms. Recorded layout times of a Kobo Clara BW suggest that a Kobo is 25 to 40 times slower than the Mac. That gives, as an estimate only, 10 to 16 ms for one part, and 0.1 to 12 seconds of idle time to measure a book. A tap waits for at most one part.

## Saved

The measurement is kept for the open book only. Saving it would cost a storage write of up to about a megabyte for a large book, and measuring again after opening is short.

The book-state record `page_estimate` keeps the page numbers stable when the book opens again. It is saved with the reading position, so it adds no write. [Book state](../storage/book-state.md#page-estimate) describes its fields and limits.

- When the book opens again at the same position with the same settings, the corrected weights become the starting weights. A complete saved estimate supplies the page and total immediately, still marked as estimates. Without one, the saved page number returns after measurement. A save in that time keeps the saved number. After a turn the number comes from the map.
- While the reader shows the whole book, the record holds the real pages of every spine item from that layout, for the settings of chapter mode. A book that Hybrid laid out as a whole opens again in the chapter with the page numbers of the whole book, also in a later slice of a long chapter.
- With other settings, only the weights carry over.
- `engine.page-estimate` checks the record, including damaged, out-of-range and oversized records. `session.reading-book` checks the save and the new opening through the book state on both storage backends.
