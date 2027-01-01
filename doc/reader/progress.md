# Reading position, progress and history

Kobo lock screens use the percentage shown in Stats.

- On the stock lock screen Nickel reads its stored book percentage, which My Books can also display.
  - Switching between Main text and Whole volume changes the next percentage write even at the same reading position. The bookmark stays at that position. With Main text selected, progress stays at 100% throughout the back matter.
  - Firmware 5 and 6 can save that percentage while the book is still marked Reading. Firmware 4 caps the saved percentage at 99% until the book is marked finished.

- Kobalt saves the position in its own profile while you read.
  - After five minutes, the next page turn, jump or layout change queues a [background save](../storage/database.md#write-batching). When the battery is at 5% or less and the device is not charging, Kobalt shortens the interval to one minute and queues pending changes before standby.
  - Sleep shows a message when its save fails, and closing offers Retry save and close.

- On Kobo and Tolino, an EPUB listed in both My Books and [Kobalt’s Library](library.md) uses the same reading position from either screen.
  - Kobalt asks Nickel to open the exact catalogue entry. Nickel checks access before Kobalt reads the book. A saved word opens its passage only when the book’s fingerprint still matches.
  - Use My Books to mark these books as unread or finished, or to remove them. Closing a book opened from Kobalt’s Library returns you there.
- FictionBook, plain text and Markdown use the same local position and reading history in Kobalt whether opened from My Books or Kobalt Library. Kobalt does not add them to My Books or send their progress to Nickel. My Books can still show them as unread.

- When an EPUB opens through Nickel, Kobalt attempts to mark it as being read once, before the reader takes input.
  - It writes the position and progress to Nickel before sleep, before USB export, at power-off and when the book closes. A busy database or an unresolved change to Nickel progress keeps the local position without overwriting Nickel. See [When Kobalt writes](../sync-data.md#when-kobalt-writes).

- The first opening imports Nickel's saved position.
  - On later openings, a newer Nickel position wins if Kobalt can find the exact passage. This includes Kobo Stack point CFIs that match the EPUB. On firmware 6, closing at the imported passage keeps the synced bookmark and percentage. After movement, Kobalt writes a new chapter path and CFI only if the CFI resolves to the same passage in the EPUB. If it cannot map the passage, the exact new position stays in the Kobalt profile.
  - If the import fails, Kobalt keeps Nickel's saved bookmark and retries the import on the next opening. It logs a `native-position-fallback` event and resumes the local position if it still resolves. Otherwise, it opens at the start of the bookmarked chapter or the book.
  - A downloaded book with no position yet opens at the start. Nickel stores `#` for such a book, for example when a store server sends a reading state without a location.
  - If Kobalt tries to restore its own saved position and the passage no longer resolves, opening fails.

- Kobalt recognizes a changed EPUB by the file size and the ZIP directory, which holds the checksum of every file in the book. When the book changes, for example after an update from the store, Kobalt discards its saved position and typography for that book and imports Nickel's position when available.

- The per-book file also records the CREngine DOM version that wrote the position.
  - Kobalt opens the book with that version again, so a saved position stays valid after an update to CREngine. A new book uses the current version. Saving progress preserves extra fields in the book's supported saved record.
  - Mark as unread still resets the record without removing bookmarks, annotations or reading history.

- On Tolino firmware 5 and 6, Kobalt saves the native `content` record and `tolino_bookmark` together.
  - The native bookmark writer keeps the reading status, position, page counts, fractional progress and sync metadata consistent. Page counts describe Kobalt's current layout; the built-in reader recalculates them when it opens the book.
  - Both records must verify before Kobalt reports a successful native save. Tolino's Kobo reading-session statistics remain disabled.

- For ordinary Nickel bookmarks on firmware 5 and 6, Nickel stores a chapter path, an element ID and a text offset, so a supported position round trip is exact.
- On firmware 4, Nickel stores only a chapter path and an element ID. Kobalt gives Nickel the element that contains the position and keeps the exact offset locally.
- For a unique text anchor, Kobalt also maps collapsed XML whitespace when the complete normalized source text matches the engine text. Source offsets remain UTF-16 offsets; export chooses the last source boundary when several boundaries collapse to the same engine position.
- For ordinary Nickel bookmarks in a KEPUB, if a page starts outside a `kobo` span, the text still cannot be matched or the span ID is duplicated, Kobalt saves the start of the current chapter to Nickel and keeps the exact position locally.
- A plain EPUB gets Nickel's element path form instead, as described below, and the chapter start only when that element's text differs. This lets Nickel update the current book, sleep cover and percentage without saving an invalid text offset.
- For ordinary Nickel bookmarks, element-only positions, including empty anchors before chapter artwork and image-only spans, save the checked chapter start without moving the exact local position. Duplicate IDs in plain EPUB use a checked element path instead of the ambiguous ID. Ambiguous chapter paths and resource read failures still prevent native position writeback.

- Kobalt writes Nickel's progress under Nickel's own database lock, through Nickel's own functions, and reads the result back on a separate connection. [Sync data](../sync-data.md) lists every field Kobalt writes, the Nickel functions it uses, and what Nickel then uploads.
  - Along with the position and percentage, it writes the progress through the current chapter as Nickel's reader does: the pages of the chapter before the current page, divided by the chapter's pages.
  - Nickel's sync uploads that value as the chapter percentage, and Nickel's reading statistics show it. If the write fails, the local position stays.
- The write marks the book for normal sync. Kobalt does not claim that the server received it.
- In a plain EPUB whose text has no element IDs, Kobalt writes and reads Nickel's own DOM point form, such as `OEBPS/chapter1.xhtml#point(/1/4/24/1:0)`.
  - It also uses this form for a paragraph without an ID inside an element with an ID, such as a chapter `<section>`, because Kobalt does not keep the whitespace between that element's paragraphs.
  - It counts every child from `<html>`, text included, and the offset in UTF-8 bytes, on firmware 4, firmware 6 and Tolino. When the source text differs from what Kobalt displays, Kobalt writes the chapter start instead.
- When a position cannot be mapped to Nickel's format at all, Kobalt records only the last-read date, reading status and percentage.
  - On Tolino, it refuses the native save instead, because the bookmark call also changes page metadata and the sync flag. Nickel keeps its own position and sync flag, and Kobalt requests no bookmark upload. Kobalt keeps the exact position locally.

- On open and wake, Kobalt asks Nickel for the server position of eligible Kobo books. A newer bookmark at a different position opens the same choice as a change in Nickel's database. Kobalt waits for your choice before it writes progress to Nickel.
- While reading, Kobalt checks Nickel's progress when Nickel reports a sync, an account update or a USB connection, including one that happened while the device slept.
  - If Nickel's signals are unavailable, it also checks once a minute. If the committed position changes, it asks "Keep reading here" or "Go to synced position", including when the timestamp is unchanged or older. It never jumps without asking.
  - If a KEPUB sync round trip only removes the character offset from the same span at the same timestamp, Kobalt keeps its precise local position without asking.

- Books downloaded through servers compatible with Kobo's built-in sync mechanism use the server's book ID unchanged. Kobalt accepts safe string IDs in Nickel's download directory, including numeric IDs. It does not require UUID syntax. The EPUB format and protection checks still apply.

- If Kobo is syncing when you select Back or Library in the reading menu, the menu closes and Kobalt waits for sync to finish.
  - Wait for sync to complete confirms the wait. Dismiss the dialog to cancel the exit and keep reading. Exit without sending progress saves your place in Kobalt and closes the book. Kobo keeps its own position.
  - A book that only Kobalt tracks does not wait for Kobo's sync.
  - If you wait, Kobalt checks for a changed Kobo position before it closes.

- On exit, Kobalt asks whether to mark the book finished when the zero-based page index is at least 90% of the total page count. When only part of the book has a layout, Kobalt uses the reading percentage for the whole book.
  - If there is no next linear page, Kobalt asks on exit or on a forward turn even below 90%. This includes very short books and books that end with non-linear sections.
  - Kobalt saves your place in its profile before it shows the question. If the reader stops while the question is open, the book remains in progress at that passage.
  - Turn on Settings > System > Nitpicks > Never ask whether the book is finished to skip both questions for all books. Kobalt does not mark the book finished automatically. Turn the option off to use each book’s own choice again.
  - Select Don’t ask again for this book before choosing Still reading or Mark as finished to stop future finish prompts for this book. The choice survives closing and restarting. Other books keep their prompts.
  - Mark as unread clears this choice with the book’s other settings. Opening a finished book starts it at the beginning and marks it as reading again. This also applies to books marked finished in the host library.
  - Book appearance, dictionary choice, finish-prompt suppression, bookmarks and annotations are preserved. Books still in progress keep their saved position.

- On Kobo, Kobalt reports reading sessions and page turns for books opened through Nickel, including the estimated words on the page just left.
- Page-turn reports fire Nickel's event from the interface thread, as Nickel's reader does.
  - The event needs Nickel's record of the book. Kobalt looks it up for the first page event of a reading interval and keeps it, as Nickel's reader keeps its own.
  - It looks the record up again after Nickel reports a sync, an account update or the end of a USB session, and for each new reading interval.
- When those signals cannot be connected, every page event looks the record up.
  - Nickel's event thread saves Nickel's events when a reading interval starts and adds the interval's reading time when it ends, so the first turn after wake does not wait for Nickel's database.
  - Kobalt does not check the signed-in account for these reports: signing out of Kobo deletes Nickel's database and restarts the device, and Kobalt closes the book when authorization changes, so a reading interval never outlives its account.
- Nickel keeps its reading history and calculates the reading pace.
  - Each active reading interval also sends Nickel's reader-shown and reader-hidden events, so Nickel records its start and end timestamps when reading history is enabled. Sleep ends the interval; wake starts a new one when reading resumes.
  - Session events use the displayed page's native percentage and mapped bookmark, even when the final book-position save has not run yet. Preparing an event changes only its temporary volume; it does not save the book position or add page-turn writes.
- Kobalt refreshes that pace in the background while reading and waits at least a minute after each query completes before requesting another.
  - Page turns use the last valid pace without waiting for Nickel. Kobalt applies that pace to its current chapter word counts and position, and saves the chapter and book time estimates with native reading time.
  - Jumps and layout changes report no words for pace training.
- On firmware 4, Kobalt accepts either the current reading-session functions or the older pair without a reader-state argument. It requires a complete pair with the same calling convention.


- Without manual or publisher-declared boundaries, Stats shows figures for the whole volume.
  - When either boundary is set, Stats uses the saved scope (Main text by default) and shows a books icon. Tap the books icon beside chart zoom to choose **Book stats for**.
  - The Book cell updates its pages left, percentage, estimated time left and word total when you select a scope. **Main text** counts the active range, including its last chapter. Its time estimate uses the remaining words in that range. **Whole volume** counts all the text in the publication.
  - The choice applies across books. Both show a total for the selected range, including words already read.

- Stats uses the same word counter on Kobo, Android and the desktop testing app.
  - It shows the current chapter with its contents position and page, a chart of chapter lengths, the word totals of the current chapter and the book below the chart, the pages and time left in the chapter and book, and the active minutes and page turns in the current reading session.
    - Forward and backward turns count when the new page reaches the screen. The time and turns use the same session boundary as the reading menu.
  - Letter and number runs form words across inline markup. One internal apostrophe or hyphen joins a run. Combining marks and format characters do not split it. Han and kana letters count individually; Thai and other scripts have no dictionary segmentation.
  - The total includes visible text before chapter headings and in non-linear spine sections. It excludes hidden elements, SVG text and ruby annotations.
  - Chapter intervals follow the EPUB's table of contents. Duplicate destinations keep separate entries, with the interval assigned to the last duplicate. A word crossing a chapter anchor belongs to the interval where it began. In full layout, time estimates skip contents entries that point to a missing file.
  - In Accurate mode, Kobalt counts words after the first page paints. In Hybrid mode, it counts during background pagination. Stats and time estimates update when the count arrives. Kobalt saves completed counts with the parsed document. Page turns, reflow and a compatible cached opening reuse them. If counting fails, the word total stays hidden and the chart uses chapter lengths in pages.
  - The chart uses the longest chapter as one linear scale for the whole book.
    - Long chapters keep their proportions across graph pages. Very short chapters keep a minimum visible height of 20 pixels at 300 PPI, scaled to the screen density. The minimum shrinks only when the available chart height is smaller.
    - Larger screens give the bars some extra height, especially when chapter lengths vary widely, while leaving part of the reading page exposed.
  - It shows every chapter on one row and pages only when bars would be narrower than 6 pixels. On phones, the caption shows the page in the chapter and hides the contents chapter count.
  - With wider bars selected, it shows 20 chapters per page. Bars keep the same width and spacing on every page. The last page aligns with the first page on the left. Short books that fit on one page stay centered.
  - On short, wide screens, the pager shares the chapter row. Bookmark shortcuts beside Stats sit on a solid sidebar with a dividing border.
  - Tap the zoom button beside the current chapter to switch between wider bars and more chapters at once.
    - Minus shows more chapters; plus shows wider bars. The button shows the next zoom action and does not stay selected. The saved choice applies to all books, regardless of chapter count.
    - Switching modes opens the graph page that contains the current reading chapter and keeps the reading position. On a short screen, the bars shrink so the word totals and the chapter, book and session cells fit above the tabs.
  - The unit beside a figure takes a second line before it shortens.
    - For Kobo books opened through Nickel, the chapter and book cells use Nickel's reading pace, including its existing history and default pace when there are too few samples. The estimates use Kobalt's word counts and chapter progress, so they can differ from Nickel's reader.
    - For files opened directly by Kobalt, time estimates start at a rough 250 words per minute and adapt to accepted reading samples. In the header and footer, a `≈` prefix marks estimates until at least 5 minutes and 3 page samples have accumulated.
    - Stats marks all time estimates with `≈`.
  - The profile saves this history across books and app sessions, including partial history.
    - Samples use the chapter's words per page and time between consecutive forward turns. Rapid paging, jumps, backward turns, pauses, layout changes and idle periods longer than 5 minutes do not add samples.
    - The history retains up to 30 minutes of accepted reading time, then gradually reduces the weight of older samples. Missing word counts leave the estimate unavailable.
  - The Activity row under the cells opens [Activity](#activity).

## Reading history

- Android, desktop and Kobo save reading intervals in Kobalt’s profile database.
  - Opening a usable reading page starts an interval. Backgrounding the app, hiding the reader or closing a book ends it. Returning starts another interval. With Ignore inactive reading time enabled (the default), Kobalt excludes time in the reading menu and Settings, including standby with a menu open. Returning to the page resumes the same local counter. Nickel keeps its usual session timing for Kobo books it opens.
  - Reading without a page turn still counts. Intervals stay in memory and save in the background with the routine activity batch.
  - The batch runs on the first activity five minutes after the last successful save, or one minute after it at 5% battery or less while not charging. Opening Activity saves at once. Pausing and sleep also save the interval.
  - Closing waits for the final interval to be saved. After an interrupted run, history keeps only the last saved duration and excludes time while the app was closed. See [Database and recovery](../storage/database.md#reading-sessions) for the fields and migration rules.

- If another Kobalt app already owns the profile, opening a book asks you to close that app first. Separate Mac worktree builds use separate profiles and can run alongside each other.

- History stays saved when a book is marked unread or removed from the library. Changed editions stay distinguishable. Previous reading-speed samples cannot supply historical sessions.

## Activity

Activity shows the reading history.

- Open Stats and tap the Activity row under the three cells.
  - The row shows today's reading, such as "30 min today", "1h 30m today" or "Just started reading", and from two days the current streak.
  - It appears only when the full chart fits above it and part of the page stays visible. On a shorter screen, such as in landscape, a fourth column beside the cells opens Activity instead.
- Activity covers the screen below the status bar.
- The first time it opens, an alert explains that Activity counts only reading sessions in Kobalt on this device. Reading history does not sync between devices.
  - It closes with OK and does not return, unless saving that choice could not run, such as while another setting is still saving.

### Activity sections

Activity's four sections are cells in the top bar, beside the close cell.

- Overview shows today's time, sessions and books, the current and best streak, this week's time per day and totals since the first reading day: hours, finished books, sessions, reading days, saved words and books read.
- Calendar shows a month with each day's reading time, the current and longest streak and the month's total. On color displays, the month, year and Less to More legend use Accent Color from Theming. Color Variety uses the Calendar icon's color. Monochrome displays, the Monochrome choice and builds with calendar colors disabled use grayscale shading. The arrows go back to the first month with reading. In portrait, the yearly grid grows to use the available width while leaving room for the month's dates and reading times. A narrow day writes its time short, such as "45m".
- Books lists each month's books with their covers, reading time, sessions and saved progress. Opening or reopening a book moves it to the top of that month's list, even before it counts as a session. Tap a book to open its page.
- Records shows the reading time by hour of the day, the longest session, the day with the most reading and the longest streak.
  - Below them are milestones: for each kind, the last one reached and the next. All milestones opens every milestone, grouped by kind, with a line under each kind that says where the reader stands and how far the next milestone is.
  - For streaks it also says whether the longest streak is still going, or when it ended and how long the current one is. When the kinds do not fit at a readable size, as on a phone, they take two pages.

- Milestones count finished books, hours read, the longest streak and reading days. Each kind has its own shape: a book, a circle, a hexagon and a rounded square. A reached milestone is filled and one ahead is dashed. Each shows the progress towards it, such as 31 / 60.

- A book's page shows its reading time, sessions and either the time left or the last day it was read, then its sessions.
  - The open book also shows how far each session went and its progress over time. A finish date appears after two completed reading days or at 10% progress if Kobalt has recorded reading time for the book. The progress chart shows the estimate as a dashed line. While the date needs more reading, the chart asks you to read more and the page can still show the estimated reading time left.
  - The date uses up to the last three completed dates you read the book. Recent reading days count more, and the gaps between them affect the date. One unusually long day has a limited effect on the expected pace. At 10% progress on the first day, today's reading time can provide the first estimate.
  - The session ranges and chart use the saved positions as percentages of the whole volume in the current layout. The heading shows the open book’s main-text percentage, or 100% after you mark it finished.
  - With a main-text boundary, the chart and heading can show different percentages for the same page. Changing the Stats scope leaves both Activity figures unchanged.
  - Other books show their reading time per day on a scale of minutes or hours instead, because Kobalt does not save their percentages per session.

- A book's page has two actions in the top bar.
  - Hide from Books takes the book out of Books and its title out of Records. Its time still counts in the calendar, streaks and totals.
  - Hidden books appear in a Hidden books row at the end of Books, where their pages show the same action as Show in Books.
  - Delete activity asks first, then deletes the book's sessions and removes their time from the daily totals of their dates. The calendar, streaks, totals and the sleep widget's reading time then drop. This cannot be undone.
  - The open book cannot be deleted, because the reader is still writing its sessions; its page offers only Hide.

- Covers come from the book files.
  - Only the books on the shown page of Books load, one at a time on a worker thread, and their small thumbnails stay in a disposable cache in the previews folder.
  - A book whose file has no cover Kobalt can read, such as a protected store book, shows the first letter of its title instead.
  - A book whose file is no longer on the device, or that has no file path, such as an Android document-provider book, shows a plain cover without a letter.

- A day counts as a reading day from one minute of reading.
  - A session counts from two minutes; a shorter one, such as opening a book to look something up, adds its time to the day but is not listed or counted. Streaks count consecutive reading days.
  - A streak stays current until a whole day passes without reading. Weeks start on Monday. Days use the daily totals of the sleep widget; days from before those totals use their sessions. Finished books are the books Kobalt marked as finished.
  - Kobalt does not save when a book was finished. Totals start when history recording started, and the All time band names that day. Landscape screens put the parts of each section side by side.

- Books groups copies with the same title and author under one monthly row. Tap the row to see each copy’s reading time and sessions. Hiding or deleting activity applies to the selected copy. A missing title or author keeps the copy separate. Hiding Activity under Hidden features leaves reading history and Stats available.

- Activity reads the history on the profile writer thread, computes its summary there too and shows it when it arrives.
  - It writes only the cover cache, the choice that the first-opening alert was shown, the list of hidden books and deletions. A hide or deletion that fails shows a notice, also when it finishes after Activity has closed.
  - The open book adds its time that is not saved yet.
