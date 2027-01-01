# Opening books

On Kobo, [installation validation](kobo-ota.md#first-boot-and-recovery) must finish before the Library or a book can open. Kobalt requests a full-screen refresh for the first reading page, including a saved page. If the loading screen is visible, Kobalt paints the page behind it before dismissing it. This lets the page use the refresh without leaving a second refresh pending for a footer update.

- My Books follows **Open books in Kobalt** for local documents as well as EPUBs. Kobalt matches FictionBook, plain text and Markdown by the file extension and the type Nickel supplies. On firmware that lists a converted `.txt.epub`, Kobalt opens the original `.txt` if available. If the original is missing, Nickel handles the conversion. Opening a document this way works with the Kobalt tab hidden. Use Kobalt Library for books Nickel skips, including `.fb2.zip`.
- The default build opens unencrypted local EPUBs selected through Nickel, regardless of their folder.
  - This includes onboard and SD storage, hidden folders, Kobo's built-in Dropbox and Google Drive downloads, and folders used by third-party sync services.
  - Local files can have any filename or use a symlink; Nickel's EPUB MIME type and Kobalt's archive inspection determine whether they are supported. DRM-free Kobo purchases and downloaded Kobo Cloud EPUBs also open, including extensionless books stored by Nickel.
  - Embedded TrueType and OpenType fonts using IDPF or Adobe font obfuscation are supported. Kobalt skips embedded fonts larger than 16 MiB and uses the book's font fallback.
  - Kobalt checks obfuscated fonts with FreeType from smallest to largest, up to 64 MiB in total. It skips optional fonts declared as fonts in the EPUB manifest if they exceed either limit or FreeType cannot read them. A damaged ZIP entry still prevents opening. The book’s CSS still determines font preference.
  - Adobe font obfuscation requires a UUID in the book's metadata. These font embedding methods are not DRM. Other resource encryption and unsupported font obfuscation still use Nickel. Book previews, PDFs and protected books use Nickel's reader.

- Kobalt opens some EPUBs that do not follow the specification.
  - The `mimetype` file can be missing. A `mimetype` file with another type is refused.
  - Bytes after the ZIP archive are ignored, up to about 64 KiB.
  - A file whose name is not UTF-8 is left out, so an image with such a name does not show.
  - A font that `encryption.xml` lists but the archive does not have is replaced by the book's font fallback.

- For an EPUB with several renditions, Kobalt selects the first OPF package. It also reads titles, authors and series from older metadata wrappers.
- Blaze follows the manifest fallback for an unsupported spine item or a scripted chapter. If the selected chapter fails to parse, Blaze tries other entries in the chain, preferring static content. It can select an XHTML, SVG or DTBook chapter. If no usable alternative exists, Blaze keeps readable XHTML. Links to a repeated chapter open the first copy. A fragment link within the chapter stays in the current copy.
- An embedded image in an unsupported format can use a supported image from the same manifest fallback chain. AVIF, JPEG XL and WebP illustrations use deferred loading and image size limits. Kobalt shows the first frame of an animation. Library covers and thumbnails also support AVIF and JPEG XL.
- FreeType decodes embedded WOFF2 fonts. Reconstructed fonts are limited to 16 MiB.

- When Kobalt is the default reader, the long-press menu in My Books offers Read with Nickel for EPUBs, including protected books and books remembered as needing the native reader.
  - This choice does not require Kobalt to read the publication. When Nickel is the default reader, Read with Kobalt still requires Kobalt eligibility. Previews, unsupported formats and disabled native Read now actions keep their native menu.
  - The choice applies only to that opening.

- On firmware 4, sideloaded filenames and saved chapter prefixes preserve literal `#`, `?` and percent sequences such as `%20`.

- Loading a local book does not require Wi-Fi or an internet connection.
  - Kobo, Android and desktop read unencrypted EPUB resources directly from the ZIP archive on the engine worker, without a loopback HTTP server. The existing source cache, resource and image limits, cancellation and access-revocation checks still apply.
  - Each resource stream closes before its read finishes, and closing or exporting a book drains the worker before releasing the publication.

- Nickel and file openings pass the inspected ZIP directory to the engine worker. The worker checks the source lease and the file identity before it reuses the directory for resource reads. The index retains at most 4 MiB of directory bytes and 4,096 entry offsets. It holds no resource bytes. It keeps one descriptor open so Linux FAT cannot assign the book a new inode between reads. The last copy of the index releases the descriptor. Changed file metadata invalidates it. Each resource still checks its local header and CRC.
- A resource that is read again must be the resource that was read before. The reader compares its CRC-32 and size with the first read, and stops the session when they differ. For a resource read from the archive, the CRC-32 is the one in the archive directory, which that read already checks. Other sources compute it from the bytes.

- The source cache loads resources in 64 KiB blocks.
  - After a successful load, it compacts the last partial block to the size of its content when the temporary copy fits within the existing 32 MiB budget. Compaction does not evict other resources.
  - This reduces unused space for small chapters and stylesheets without reducing the cache budget or changing resource contents. Saved reading data and disk cache formats stay unchanged.

- On a first chapter opening without saved marks, Kobalt waits for the reading page or menu before scanning for the start and end of the main text. A page turn can interrupt this scan. The completed scan supplies both the chapter view and the background layout of the whole book. When the EPUB is eligible for the parsed-book cache, Kobalt reuses the [saved boundaries](../storage/book-state.md#main-text-marks). If you edit a mark, Kobalt can still read the table of contents and resolve the selected chapter’s target.
- Kobalt removes the recognized original `kobostylehacks` CSS block from chapter input before rendering. This restores publisher heading and paragraph spacing, relative font sizes and link colours. The book file stays unchanged. The wrapper-only rule used by kepubify and blocks with unknown or custom additions remain intact.

- Nickel stays responsible for authorization.
  - Kobalt receives an opening only after Nickel accepts it, then reads the EPUB's ZIP entries directly. It checks the publication structure and lets CREngine load its reading sections before displaying the book.
  - Protected content, source access failures and books the engine cannot load still offer fallback to Nickel. A store purchase keeps its existing book identity and uses the same progress, completion and sync integration as before.
  - Direct loading does not turn it into a sideloaded book.
  - If the device cannot start the profile worker or the worker that reads from Nickel, Kobalt tries again once after half a second. If both attempts fail, the reader can go back or open the book in Nickel. Kobalt does not mark the book as incompatible.

- On Kobo and Tolino, Kobalt requests the [built-in reader's CPU allocation](../nickel-views.md#nickels-reader) when it accepts a book. This also applies to local books in the Kobalt Library. Nickel decides how many cores it can supply. Kobalt continues opening without waiting for Nickel. If the event is unavailable, Nickel keeps its existing policy.
  - The request lasts through reading, including sleep with the book open. Kobalt releases its own request on close, cancellation, failure or handoff. A background preload or a book kept in memory after close holds no request.
- In Nickel on Kobo and Tolino, Kobalt starts opening the book immediately. The loading screen can still appear during a wait for sync or annotations before Kobalt shows the first page.
  - Hybrid and Fast check the opening stage 350 ms after you lift your finger. If Kobalt is still reading the book or parsing the text, it shows the logo and Cancel. It skips the logo if it kept the book in memory or has started styling the text. The page replaces the logo as soon as it is ready. Without a recent release, the delay starts when Nickel hands over the request.
  - Accurate shows the cover or logo and opening status after 700 ms from the handoff.
  - In all three modes, the progress bar and a short message appear only if the book is still opening three seconds after release. Kobalt shows “Opening your book” above the bar and “This may take a while” below it. The bar shows the current opening step. Cancel stays available.
  - For a switch from Recent books in Nickel, Kobalt counts from release on the next book. This includes the time to check the selection, save the previous book and close it.
  - Cancel stops the engine at its next safe point during chapter parsing or layout. You can select another book without waiting for the rest of the chapter.

- When you select a book in the visible Kobalt Library on PocketBook, Android, Kindle or desktop, the Library stays on screen while the book starts opening. A fast opening goes straight to the first page. Hybrid and Fast show the Kobalt logo after one second, or 1.35 seconds if page layout has started. Accurate shows the cover or logo after 700 ms. The progress bar and a short message appear after three seconds. These delays start when the Library accepts your selection.
  - When you switch from Recent books, Kobalt saves and closes the old book first. It can keep the last frame on screen while the next book opens. The same delays apply from the start of the new opening. If the selection becomes unavailable, Kobalt returns to the Library or PocketBook Home.
  - On a cold PocketBook launch, Kobalt shows its logo and “Starting Kobalt…” after it checks the interface fonts. The caption disappears when the book starts opening. The logo stays until the first page appears. When you open a book from Home, Kobalt waits to build the Library view until you visit the shelf. It still checks the book's Library mark and PocketBook progress before opening.
  - A second PocketBook launch forwards the request to the running task before opening a display. When you select a different book from Home, Kobalt puts the logo in the task framebuffer before bringing the reader forward. It saves and closes the old book under the logo. Save and finish prompts appear above it. Kobalt registers the open book with the firmware task manager. See [PocketBook startup checks](../validation/pocketbook.md#shutdown-and-startup).
  - A live PocketBook reader checks the file, PocketBook profile and stock progress on the writer thread before resuming the same book. An unchanged book resumes without a loader. If PBReader moved forward or backward, Kobalt follows the exact passage in the same reader. It reopens the book if the passage cannot be resolved or if the file or profile changed. A retry keeps the original Recent books source. If the passage still cannot be resolved, Kobalt keeps the local page and preserves the native position and timestamp.
  - Android Open With paints the opening screen before starting a cold reader. If you already have a book open, Back during its save keeps that book open. Kobalt discards a new private copy if you cancel or replace the request before the Library accepts it. After it closes, Back returns to the Library. Back cancels a pending copy or opening, including the wait for the first paint. Back at the root of the Library exits the app.
  - Use Cancel on a file loading screen to stop that opening. Before the old book closes, cancelling its save prompt leaves the old reader open. After it closes, cancelling the new opening returns to the Library or PocketBook Home. The held frame is only an image. A failed opening shows an error at the return destination.

- The progress screen normally shows a small cover when one is available. Otherwise it shows the Kobalt logo. The caption, progress bar and status line keep the same positions.
  - On Kobo 4.x, Tolino 5.x and both brands on 6.x, Kobalt looks for a single visible Nickel tile that matches the book and its image. It uses the decoded image at its original dimensions. My Books can draw a list without those tiles. If there is no match, Kobalt tries only Nickel’s small grid thumbnail, then shows the logo. Hybrid and Fast skip both lookups.
  - For local files opened from Kobalt's Library, Kobalt uses the shelf thumbnail, up to 240 × 360 pixels. Kobalt shares the decoded image when available. Otherwise it can read the stored Library thumbnail. Outside Kobo and Tolino, if the thumbnail is missing, the engine can supply the cover as it opens the book.
  - To use the logo for every book, select Do not show book cover while opening in Settings > User Interface > Nitpicks.
  - The progress bar moves in three steps, because each change costs an e-ink refresh: the text is read, the pages are laid out, and the reader is built. A book that takes longer than two seconds also fills the current step in a few parts. The full bar shows before the page replaces it.
  - Outside Nickel, the status line starts with “Preparing your book”.
  - Confirmed reuse of a retained book or a parsed-book cache changes it to “Reopening your book”. After four seconds, either path shows “This may take a while”. The delay does not restart when reuse is confirmed.
  - The file opening worker checks the EPUB before the reader loads or imports saved book data. It reuses the ZIP directory for the rest of that opening. Reloading starts a new check, even when the reader keeps the parsed book.
  - The file reader reuses the shelf image for the last-book record when possible. Otherwise the engine prepares a thumbnail. Once the page is ready for presentation, the profile writer encodes the thumbnail and saves the record. A cancelled opening leaves the previous record intact. My Books skips this step. Sleep screens still use the selected sleep settings.

- Kobalt warns only when the displayed page paints text or an image with unsupported writing-mode formatting.
  - A warning icon appears beside Bookmarks in the reading menu. Tap it to see the notice. The icon clears on supported pages, including pages in the same chapter. Both displayed columns and visible in-page footnotes contribute to the warning.
  - Unused CSS rules, supported overrides, hidden content and unsupported formatting elsewhere in the book do not cause a warning. The notice does not open automatically.

- The renderer retains unsupported writing-mode intent through selector matching, inheritance and `!important`, separately from its rendering fallback. This does not change page pixels. Kobalt does not scan the whole publication for formatting before opening. Archive validation, source access failures, protected content and unreadable publications still stop opening. On Kobo, an opening failure offers the built-in reader.

- The `page-formatting-warning` log identifies the displayed page and its canonical source position. Retained and parsed-cache reopenings derive the warning from the newly displayed image, rather than keeping a warning for the whole book.

- Nickel's More > Settings shows Manage Kobalt in place of About <device>, which shows Kobo's regulatory eLabel. System Integration contains Open books in Kobalt and, on supported firmware, Show Kobalt Library. On supported color Kobo readers, it also contains [Use grayscale across your Kobo](display.md#grayscale-on-kobo). The same choices are available in Kobalt's [System settings](settings.md). About Kobalt shows the version, the build number with its commit, and the Qt version. Back returns to the Settings list.
  - Show Kobalt Library adds or removes the Kobalt tab without a restart. It leaves the default reader unchanged.
  - Manage Kobalt uses Nickel's text size. Large Print also enlarges the checkboxes. The grayscale confirmation uses 125% text when Large Print is on and 100% when it is off. You don't need to restart your Kobo. If the settings fill more than one page, swipe or use the scrollbar to turn pages. Tap the page number to go to a specific page.
- Open books in Kobalt is on after installation. Turning it off sends future openings from My Books to Nickel's reader. Long-press a supported book to open it once with the other reader. Both choices work whether the [Kobalt tab](library.md#kobo-and-tolino) is visible or hidden.
- On firmware 6, Nickel prepares pages of its books in the background for its own reader. Kobalt stops this work while installed, even when Open books in Kobalt is off.

- Kobalt supports horizontal Chinese, Japanese and Korean text, and vertical Chinese and Japanese text declared with `writing-mode: vertical-rl` or `vertical-lr`.
  - The `-epub-` and `-webkit-` forms are also supported. A book can alternate vertical and horizontal chapters. A block, table, table cell, float or inline block can also change direction within a page. A block that is larger than the page starts on a page of its own.
  - An inline element that changes direction without `display: inline-block` is accepted, but may render sideways, overlap or extend beyond the page. Sideways modes and legacy vertical declarations remain unsupported. Kobalt opens these books and warns on affected displayed pages.
  - Language alone never selects vertical writing. A font with vertical glyphs, such as the bundled Noto Serif CJK, gives the best result. Kobalt turns the brackets of other fonts and places their punctuation by the position in the glyph.
  - Symbols such as `℃` and `★` stand upright. `text-emphasis-style`, `text-combine-upright` and `text-orientation` are supported, with their `-epub-` and `-webkit-` forms.
  - A full vertical page has the same space on both sides. A page that ends early starts at the right margin.

- If Kobalt cannot load an EPUB, it keeps the full-screen Kobalt view and shows a confirmation card titled “Couldn't open this book”. Choose “Try built-in reader” to let the device try the original opening request, or “Go back” to cancel.
- A book from the Kobalt Library that cannot open returns to the Library with a dialog titled “Couldn't open this book”. It says “This book is protected” for a protected book, including one with Adobe's `META-INF/rights.xml`. It says “The book is no longer available.” if the file is gone, and gives another specific reason if Kobalt knows one. Otherwise it says “The file may be damaged or incomplete.”
- Kobalt checks authorization again before continuing. A book with explicit protection metadata keeps the normal cover or logo and progress bar positions.
- The completed bar names the device, for example “Letting Kobo handle this book.” A redirect arrow appears above it and “This book is protected” below. Kobalt continues automatically after three seconds. For a remembered route, the line below names the built-in reader, for example “This book uses Kobo's reader.”
- During handoff, a temporary copy of the splash covers the library while the native opener runs. The modal Kobalt window closes first, so native messages remain visible. The copy is removed when the native opener returns.
- Protected routes and accepted “Try built-in reader” choices after a completed content rejection are remembered in memory until Nickel restarts. Authorization, resource-transfer and saved-position failures are not remembered.
- Reopening an unchanged remembered book shows the handoff screen for three seconds without retrying Kobalt. Changing the book file invalidates its remembered route. “Go back” does not remember a failed opening. An unreadable file alone is not treated as proof of DRM.
- Previews, PDFs and other unsupported formats open directly in the built-in reader without a Kobalt screen.

- While a book is open, Kobalt checks authorization again after sync, a profile update, a volume change and wake. Removal of the book, sign-out, a change of account, subscription closure and loan denial close the book. Closing for authorization abandons native writes but still waits for local reading data and annotations to save. If this save fails, pressing Home cannot bypass Retry or Quit. If the device sleeps while waiting, Kobalt retries the local save after unlock and shows the choice again if the save still fails. If the device shuts down while waiting for a choice, Kobalt tries the local save once more within the shutdown deadline.

- Closing a book waits for local reading data and for Nickel's progress and reading time to finish saving.
  - On Kobo, as in Nickel's own reader, one short transaction on the interface thread ends Nickel's reading session and saves the progress and the reading time together. Nickel's event engine keeps the session's events and saves them on its own schedule.
  - The close never waits for Nickel's event thread, which runs with idle priority and can wait seconds for the processor while the device is busy, for example during a sync after a restart.
- When you close from the reading menu, the menu stays visible with the return button pressed until the next screen or a dialog appears. Kobalt keeps the painted press through release to avoid refreshing the same button twice. The next book starts with the button released.
- Kobalt disables input while it saves.
  - If an ordinary close is still waiting after seven seconds, the reader offers Keep reading or Retry save and close. When Kobalt has already saved the place in the book and only Nickel's records wait, it also offers Close without waiting.
  - That closes the book at once. Kobo’s reading time and progress or Tolino’s built-in reader progress might still be waiting to update.
- Nickel's database can stay busy for a while after a restart or a USB connection, which is when this wait is most likely. An outstanding write can still finish.
- An exit request pauses background pagination, including a queued whole-book layout. Choosing Keep reading resumes the work at the current position.

- Choosing Keep reading prevents a late reply from closing the book. On Kobo it also cancels the request to go Home, so a later exit from the reading menu returns to the previous screen. Going to sleep during an ordinary close also cancels the close request. The pending save can finish in the background, and the reader accepts page turns on wake.
- If the reading-time save fails, Kobalt asks the platform to retry once the reader is awake. On Kobo, Nickel keeps the unsaved time for the next progress write so a database write cannot interrupt a page turn.
  - You can turn pages throughout. If the retry fails, Kobalt offers Retry save and Keep reading on the current page. When Kobalt saves a different position from the resumed reading session, it dismisses the old warning.
  - A save started before wake can finish later without dismissing it. Nickel retains any reading time it still has to write.
- Closing shows no saving overlay or progress bar.
  - A failed save keeps the book open and offers Retry save and close or Keep reading. If a retry returns a save error, Quit without saving becomes available with a warning that unsaved progress or annotations may be lost.
  - Quitting cancels native save retries and uses the normal teardown to drain work already queued. Keep reading resets the retry choice.
- Native progress conflicts still ask which position to keep. If a new position arrives from Nickel or KOSync while a save error is on screen, choosing Keep reading lets Kobalt show the pending position choice.

- If a saved Kobalt position no longer resolves, Kobalt opens at the start of its chapter.
  - If the chapter cannot be identified, Kobalt opens at the beginning of the book. After a book file changes, an old chapter number cannot identify the same chapter. Kobalt uses the current native position when available, or the book start.
  - A successful opening immediately saves the recovered position. The event log records `position-recovered` with the previous and the recovered position.

- When you return directly to Nickel, Kobalt can keep the parsed document for a faster reopening. Nickel checks authorization again. Opening Kobalt Library, opening another book in either reader, handing a book to the built-in reader, USB storage export, an account change or a restart releases it. Enabling the Library tab alone does not release it.

- The file reader controller owns one opening request, its source lease, the reader window and the book session. Android, desktop, Kindle, PocketBook and the local book route inside Nickel use this controller. Nickel keeps its own coordinator for My Books. The host chooses the return destination and owns the screen that stays visible during a switch.
- On PocketBook, Android, Kindle and desktop, Kobalt can prepare the reader fonts while the Library is idle. Closing a book to the Library releases the document. Reopening checks access and the file again, reads the saved position and can use the parsed-book disk cache if the provider permits it. Backgrounding an open reader on Android or PocketBook keeps the live book while the task survives.
  - These hosts prepare navigation controls and bookmark shortcuts up front. Kobalt clears links, reading stats, bookmark actions and recent-book selection before reusing the controls.
  - PocketBook keeps a hidden reader window on the same canvas between books. On a normal close it releases the reading page, document and book callbacks. It replaces panels that displayed book content before opening the next book. USB and shutdown release the reader. Android, Kindle and desktop build a new reader window for each book.
  - When you open a book directly on PocketBook, the engine looks for fonts while Kobalt prepares the profile and window. If the first chapter fits on one page, such as a cover, Kobalt can prepare the next chapter while it paints that page. Background pagination still waits for the first paint.

- On a previously validated Kobo installation, the asset worker copies the placeholder faces and discovers the firmware fonts during startup. This can overlap Nickel's first display refresh. Kobalt does not delay Home or wait on the UI thread for the scan. After the assets pass verification, an opening can retain the tap while the worker finishes. Qt registers the prepared files on the UI thread. A new installation still follows the sample book validation path.

- When Nickel and the verified assets are ready, Kobalt prepares a hidden reader window and its controls in Nickel's page stack. This includes the navigation bar, Zen controls, bookmark shortcuts, and brightness and progress notices. Kobalt also loads the regular Libron and Jost faces into the existing font cache. The page stays out of the navigation history until a book opens. If the stack is unavailable or changes, Kobalt can build a new window at opening.
  - Kobalt's Library prepares controls for local books. A cold book launch from PocketBook Home or Android Open With prepares the controls during the loading screen, after its first paint.
  - On Kobo, font preparation, the toolbar, Appearance, Header and footer, Settings and Zen run on separate turns of the UI event loop. Nickel can handle input between turns. Opening a book finishes any missing controls.
  - Preparation applies the reader theme. The reader keeps those colors when the book uses the same theme. Kobalt binds the controls to the book before showing the first page. When returning to the Library, Kobalt prepares replacements for panels that were destroyed with the book.
  - When you return to Nickel on firmware 4, Kobalt hides the reader, takes its page off Nickel's stack and keeps that page for the next book. On newer firmware, Kobalt hides the reader and moves it to the next hidden page before Nickel removes the old page. When you return to Kobalt Library, Kobalt hides the reader on the same page and shows the shelf there. In both cases, it releases the reading page, book callbacks and timers. It keeps the navigation bar and clears return links, reading stats, progress, Search and bookmark shortcuts. It replaces content panels that showed the previous book, such as Bookmarks or the image viewer. A change to the view stack or interface size can require a fresh window or controls. USB storage release discards the prepared page.

- After preparing the hidden controls, Kobalt can preload the last book on the engine worker. A startup import gets one extra half second to finish. Kobalt skips speculation if it cannot confirm the scanner is idle, a touch arrived in the last second or Nickel is the default reader. It checks again after looking up the book. Installation validation and returning to a book after an update have their own rules.
  - It prepares only plain EPUBs still on the device. Native providers skip preloading even when they allow disk caching. The worker can restore the parsed book from disk. A tap during preparation cancels it. Once preparation finishes, Kobalt keeps the parsed document in memory, as it does after a normal close.
  - Prepared and retained books use the same cover setting as other books in Accurate mode. Hybrid and Fast skip the lookup. Kobalt checks authorization, opens a fresh source through Nickel and reads the current progress and settings before it binds the book to the reader window.
  - The `book-preload-skipped`, `book-preload-start`, `book-preload-end` and `book-preload-cancelled` events record the background preparation.

- A retained book eligible for the parsed-book cache can keep one rendered page in memory. Kobalt drops the neighbouring pages and decoded images. It skips pages with pending images, pages over 6 MiB and pages that would leave too little free memory. Reopening still checks the publication and fresh access. The engine uses the page only if the current layout, appearance and page number match. It rebuilds links, annotations and progress for the new session.

- On Kobo, Kobalt saves the parsed document and pages of a book opened through Nickel in `.adds/kobalt/userdata/.cache/` when using Hybrid or Accurate mode and the [provider allows disk caching](../storage/caches.md). Once the whole book is ready, Kobalt can start saving it while you read the chapter.
  - A later opening of the same unchanged book restores them instead of parsing and laying out the book again, also after a restart. Different typography or screen size reuses the parsed document and lays out only the pages.
  - Kobalt checks authorization before opening the provider every time. Before reusing a cached book it also reads text through the current provider. A changed book file or an incompatible parsed-book format opens without the old cache entry.
  - Release versions alone do not invalidate the cache. A compatible rendering-policy change keeps the parsed document and rebuilds styles and pagination. After a successful cache save, Kobalt removes older cache entries for the same book. Entries for other books remain available.
  - The cache holds at most 128 MiB and removes the oldest books first. With less than 256 MiB free on user storage, books open and close without it.
  - A failed write to the cache leaves that entry unused and does not interrupt reading.

- Kobalt uses the built-in EPUB provider for ordinary EPUB and KEPUB files. The Library also opens [FictionBook, plain text](library.md#fictionbook-and-plain-text) and [Markdown files](library.md#markdown) directly. On PocketBook, Home and Open with still use only the EPUB and EPUB3 associations.
- Kobalt checks which providers are eligible before it asks them to match the path, book ID and media type. The first match wins. If the selected provider fails to open a book, Kobalt reports the opening failure without trying another provider. If no provider matches, Nickel handles books opened from My Books. The file reader reports an unsupported format.

- Protected-book routing checks Adobe and LCP flags, Kobo key-record presence, and Tolino protection metadata on both firmware brands.
  - By default, Adobe DRM, Kobo DRM, Tolino encryption and unknown protection flags stay in the built-in reader. A watermark alone does not exclude a book. Protection queries read classifications and record presence, never key values. A metadata query failure keeps the built-in reader active.


- EPUB 2 books can use DTBook XML for chapters. Blaze reads headings, paragraphs and links, including note references within a chapter and NCX links to a passage inside a chapter. This covers text reading only.

## Limits

- Kobalt tolerates repeated manifest items when every attribute matches. Conflicting declarations with the same ID remain unsupported.

- Single-disk ZIP64 archives can store chapters past the 4 GiB offset. Kobalt reads individual resources on demand. The directory limit is 4,096 entries and 4 MiB, and the total expanded size limit is 4 GiB. Resource encryption is unsupported except for IDPF and Adobe font obfuscation.
- SVG input elements can nest up to 64 levels. Rendering skips references that would extend an active SVG reference chain beyond 16 levels.
- Resources are limited to 32 MiB each, and the source cache to 32 MiB in total.
  - Images above the limits show a placeholder. An optional image that cannot load shows a warning and does not stop later images from loading. Renewing the source allows another attempt. Cancellation, revoked access and changed resource bytes still stop the session.
  - Interlaced PNG images whose decoded storage exceeds 64 MiB are not rendered, including images embedded inside other resources. The parsed document, fonts and page images are outside the source-cache budget.
- Exact page numbers after a typography change require a new layout of the whole book. Hybrid shows the current section first and follows [Hybrid engine pagination](settings.md) for the rest.
- Hyphenation dictionaries cover only the languages listed above.
- Notes and custom tap zones are not available.
- Android and desktop reading-time estimates approximate words per page from each chapter's word count and layout. Illustrations and uneven text density can affect accuracy. Kobo uses Nickel's pace and Kobalt's source word counts.
