# Library

The library is the starting screen on Android and in the desktop app.

## Recent books

Turn on **Recent books** in Settings > Controls > Reading Menu. This option is off by default. Tap the books button beside the return button to see the covers and titles of your recent books. The panel shows as many books as fit in one row. Wider screens show more books. Tap a cover to resume that book. To close the panel, tap the books button again or tap outside the panel.

After the first page appears, Kobalt prepares one row of titles and covers in the background. It also starts this check when you turn on Recent books. If you open the panel during the check, it shows the results as soon as the check finishes. Kobalt keeps local titles and covers in memory while the book stays open.

Kobalt refreshes the list after a Library change or a removal. On Kobo, a sync or USB storage change also refreshes the list from My Books the next time you open the panel. Kobalt checks document provider access each time you open the panel.

Press and hold a cover and choose **Remove** to remove a book from Recent books. This does not delete the file, change the Library order or reset your reading position. Opening the book again adds it back.

On Kobo, you can use Recent books with Standalone Mode off. Kobalt lists the EPUB and KEPUB books you read most recently in My Books, including books you read with the built-in reader. It skips the current book and files that are no longer available. Kobalt checks the file again when you tap a cover. It saves your place and asks Nickel to open the selected book in Kobalt. Removing a book from the drawer leaves My Books unchanged.

On PocketBook with Standalone Mode off, open a book in Kobalt from Home or the PocketBook Library. Recent books uses the active PocketBook profile. It lists available EPUB and EPUB3 files in reading order, newest first. It skips the current book and hidden books. Kobalt uses PocketBook’s thumbnail when available. Otherwise, it shows the title on a plain cover without opening the EPUB. Removing a book from the panel leaves PocketBook’s history unchanged.

When you use Kobalt’s Library, the panel lists the most recently opened books in that Library, newest first. It skips the current book, hidden books, books marked unread and books you have never opened. Hide finished books applies here too. Turning off the shortcut leaves the Library’s reading history intact.

The Library checks files in the background, newest first, until the row is full or it runs out of candidates. A missing file, a directory or an unavailable document makes room for an older book. A missing local file leaves Recent books until you open it again. A document that temporarily loses access can return when access is restored. On Android the check uses the document provider even if the cached copy still exists.

On Kobo, Recent books uses the grid cover from My Books when available. Standalone Mode can also use the cover in Kobalt’s Library. If no cover is available, the panel shows the title on a plain cover.

The reader checks the selected book again before closing. If it is unavailable or the user cancels a save prompt, the current book stays open. After saving and closing, the host checks the selection once more. If the book disappeared during the save, Kobalt returns to the Library. On PocketBook with Standalone Mode off, it returns to the screen that opened the book.

## Library views

- The Library shows books in the folders the user adds and books opened individually, including external Open With requests. Closing a book returns to the library. On PocketBook, the Applications tile opens PocketBook integration when Standalone Mode is off. Select Kobalt as the default EPUB reader to open books from PocketBook, or turn on Standalone Mode to browse Kobalt’s Library. Select Finish to save the default reader and exit Kobalt. Select Continue for Standalone Mode to open Kobalt’s Library. Standalone Mode keeps the current EPUB association. Open More > PocketBook integration in Kobalt’s Library to switch back to the PocketBook Library. To restore the previous EPUB readers, turn off Use Kobalt as the default EPUB reader in the reader’s System settings. An EPUB selected in PocketBook Home or Library opens directly in the reader in either mode. Closing that book exits to PocketBook. On Kobo the library appears only in [Standalone Mode](#kobo-standalone-mode); otherwise Nickel shows the books.

- In PocketBook Standalone Mode, the Library scans the internal books folder and EPUBs at the root of a mounted SD card (`/mnt/ext2`) and in its subfolders. The scanner skips hidden files, hidden folders and symbolic links. After inserting a card, choose More > Rescan books. Scanning with the card removed keeps its catalog entries.

- On first use, the library header stays visible above a compact empty state with Open a single book and Choose folder. Sorting, view choices and paging stay hidden until books or a folder are added.

- On Android, Choose folder opens the system folder picker.
  - Kobalt keeps read access to the folder after restarts and reads its books in place, including subfolders. Hidden folders and files are skipped.
  - Opening a library book copies only that book into a cache in app-private storage; the copy of the previous book is deleted. Android reuses the cached book when its size and modification date match the folder scan.
  - A missing date forces a fresh copy.

- On the Mac, File → Add Library Folder also adds a folder. The Folders screen pages long folder lists and the controls below them. Its arrows and hardware page buttons wrap between pages.

- The header shows Library and the number of books, with Search and More cells.
  - The Library is the root screen and has no Back cell. Below it, the sort caption opens the sort and filter choices, and three cells switch between the views: Home, List and Cover grid.
  - The view is one setting for the whole library, and Cover grid is the default. The sort applies to List and Cover grid; on Home the caption reads Now reading and opens nothing. Views show pages, not a scrolling list.
  - On a phone in landscape, List shows two columns with up to two rows per page. Books run from left to right, then top to bottom.
  - A centered card taller than the screen, as on a phone in landscape, keeps its first row and its buttons and pages the rows between them. The pager turns them, and a horizontal swipe or a hardware page button does the same.

- Home shows only the books in progress, as large covers from the top of the page, the most recently opened first. Under each cover, the bar and the percentage show how far it is read. With none in progress, it says that books you are reading appear there.
- List shows one row per book with a large cover, the title, the author and the series. The right column shows the percentage read with a bar, New or Done.
- Cover grid shows only covers, in 2:3 cells.
  - A book in progress has a thin outlined bar under its cover that shows how far it is read. Cover size, in the sort and filter choices, sets a target width: Small, Medium (the default) or Large.
  - The grid uses the nearest whole number of columns and rows for that width, and covers shrink a little to fill the page both ways. Medium shows 4 by 3 covers on the 6- and 7-inch previews.
  - Long-press a cover to see its title and author.

- Sort by Recently opened, Recently added, Title, Author or Series.
  - The series comes from the book's EPUB 3 collection metadata or Calibre's series tags. Titles and authors sort without case or accents, and numbers in titles sort by value.
- Show offers All books or Hide finished.
- Search filters the current view by title, author and series, without case or accents.
- On a screen shorter than 3.4 inches, such as a phone in landscape, Sort by, Show and Cover size stand side by side in their own columns.
- Each view shares the space a page cannot use equally above, between and below its rows, so pages look the same on every screen size.

- Tap a book to open it; a pressed cover gets a heavy frame and a pressed row turns gray.
  - Long-press a book for Cancel sync or Start reading, Mark as finished, Mark as unread and Remove from library; a patterned backdrop covers the library behind this menu.
  - Mark as unread returns a book to Not started, clears its book-specific settings and restarts it at the beginning. Bookmarks and annotations stay saved. On its next opening, the book uses the current text defaults, including inherited settings when enabled.
  - On Kobo, marking a book unread in Nickel also clears Kobalt’s saved settings and position when it is next opened. Removal asks first.
  - It does not delete a book file in a folder, and the book comes back when the folder is scanned again. On Android, removing a book opened on its own deletes Kobalt's copy of it. Reading progress stays on the device.

- A book is Reading after it was opened, and Finished when the reader saved it as finished or it was marked as finished.
  - Progress comes from the reader's saved page when the book closes. The Library shows main-text progress. It counts the page on screen and rounds the percentage down.
  - For example, page 1 of 83 shows 1%, page 82 shows 98%, and page 83 shows 100%. A one-page book shows 100%. When the book has main-text boundaries, progress is 0% before the main text and stays at 100% after it.
  - The Stats scope setting affects Stats and the sleep screen. The Library keeps showing main-text progress. Chapter percentages use the same rule within the chapter. Progress bars use the corresponding fraction. Reflow can change percentages because it changes pagination.
  - Existing Library percentages update when each book next saves its position.

- More opens Add folder, Open a single book, Library folders and About Kobalt.
  - Android also offers [Resource Folders](android.md#resource-folders) for dictionaries, fonts and custom icons. About Kobalt is the last item. It shows the same version, Qt version, build identifier and acknowledgments as About in reader Settings. It works before any book or folder is added.
  - Back returns to the Library. In Acknowledgments, Back returns from a license to the projects, then to About. These actions share a framed card with the book menus and a patterned backdrop over the library.
  - Tapping outside closes the menu without opening a book. Library folders lists each folder with its number of books. Remove a folder to take its books out of the library; the files and reading progress stay on the device.
  - Check for new books at start is on by default. Rescan all folders checks every folder now.

- The first scan of a folder reads the title, author, series and cover of every EPUB in it.
  - Later scans compare file names, sizes and dates, and read only new or changed books. After a metadata update, Kobalt reads folder books and individually added books again in the background. A complete folder scan removes entries whose files are gone. On Android, an incomplete listing keeps the folder’s existing entries.
  - Protected and unreadable files are not shown. While a scan runs, the sort caption shows the number of books found, with the six-square loading indicator, and the library redraws at most once a second.
  - The library catalogue is saved in `kobalt.sqlite`, with cover thumbnails in `library-covers/`. Library preferences stay in `reader-settings.json`. Existing `library.json` catalogues are imported and retained under `migration-backup/`. Damaged or unsupported catalogues are preserved and block saves until the problem is resolved.

- List rows share all the space between the view toolbar and the pager, without the cover grid's top gap. Rounding is distributed across row boundaries, so no strip is left below the last full row.

- The library follows the reader's dark mode setting.

- On Android, the Qt window and activity both use edge-to-edge layout. The activity reports its surface bounds and visible system-bar and cutout insets together. The Library reserves this space on cold launch as well as after closing a book. Showing or hiding the bars updates the content area even when the screen dimensions stay the same.

## Kobo Standalone Mode

- Standalone Mode makes Kobalt a separate reader on Kobo and Tolino, with its own library, as KOReader is. It is off by default; see [Settings](settings.md) for turning it on. Manage Kobalt in Nickel's More > Settings also turns it on and off.

- Once the Kobalt tab is available, Nickel keeps its own books.
  - My Books opens every book in the built-in reader, and book menus have no Read with Kobalt.
  - Kobalt writes no progress, reading sessions or read status to Nickel's database, and Nickel's progress is not copied to Kobalt.
  - Kobalt does not prepare Nickel's last book in the background at startup, because Nickel's books never open in Kobalt.

- Nickel's navigation bar gets a Kobalt tab before More, with Kobalt's mark drawn on the canvas and in the ink colors of Nickel's icons. Kobalt adds the tab after NickelMenu applies its tab settings, including when More is hidden. If Kobalt cannot add its tab, books can still open in Kobalt from Nickel.
  - The tab shows a panel as one of Nickel's own pages, as Home and My Books are, between Nickel's status bar and navigation bar. Kobalt pushes it through its own controller, as Nickel pushes its pages, so a USB connect removes it with Nickel's other pages. In Nickel's own fonts and sizes, it shows Kobalt's logo as on its About page, with the wordmark as far below the mark as on the loading screen, says that Kobalt is in Standalone Mode and offers Open Library.
  - Another tab shows that tab's page again. Nickel's own views, such as its settings, the USB screen and the sleep and power-off view, cover the panel as they cover Home.

- Open Library shows this library as a page of Nickel's view stack, as Nickel shows its own reader. A book opened from the library replaces it inside that page, so opening and closing a book never shows Nickel in between. Nickel's own dialogs and views, such as the USB question and the sleep view, lie over the page as they lie over Nickel's reader. See [Nickel views and display](../nickel-views.md).
  - A firmware without the functions for that page does not open the library. Firmware 4 and 6 have them.
  - Kobalt uses the screen density of the device for the Library and for the default text size in a new book. It keeps existing text size choices.
  - Each time the Library opens or rescans, Kobalt checks `.adds/kobalt/books` first. If it finds at least one readable EPUB or EPUB3 there or in a subfolder, it scans only that folder and its subfolders. My Words in the Library shows words from that folder. There is no setting to turn this on.
  - Remove the last readable book to return to the usual Library on the next scan. Kobalt keeps the progress, marks and covers of books outside the folder while they are out of view.
  - Kobalt skips hidden files and subfolders, symbolic links, unreadable books and books that Nickel marks as protected. The usual scan skips hidden folders such as `.kobo/kepub` and `.Trashes`. Kobalt keeps `.adds/kobalt` out of Nickel's library scan.

- Books open straight from their files. The reader's arrow reads Library and returns there. Closing a book shows the library at once, with one clean refresh, while the book finishes saving. A book chosen meanwhile opens when that ends, and the closed book's progress appears on its cover then. Exit Kobalt, in the library's More menu, returns to the Kobalt tab.

- On supported firmware, the open Library holds Nickel's silent Wi-Fi connections off, including while you read a Library book. It lets Nickel reschedule automatic sync before Nickel starts waiting for a connection. If either firmware hook is unavailable, Nickel keeps its usual behavior. Nickel usually connects after every wake and for image downloads, and it can sync on that connection. Kobalt's own connections still work, such as KOSync and a page that opens in the browser. Exit Kobalt ends the hold.

- Kobalt names each book by Nickel's ContentID, a literal `file://` path. Settings, positions, highlights and statistics are therefore the same in both modes.

- Sleep and power-off while the library shows draw the [sleep screen](sleep.md) that Home gets, for the library's most recently opened book instead of Nickel's last-read book. The title, author and progress come from the library, and the full-size cover from the book file, so it also works for books that Nickel does not know. Before the library has opened any book, the sleep screen shows Kobalt's logo with the status bookmark instead of Nickel's last book: black on white while asleep, white on black when powered off. This screen does not follow the sleep style.
- A book from the library shows its own sleep screen, as in normal mode. USB and power-off close a book from the library and save the library first; sleep keeps it open.
- While the library shows, Nickel's own dialogs, such as the USB connection question, open above it, as they do above an open book, and Nickel's screen does not draw through it. Sleep goes straight from the library to the sleep screen, and wake straight back.
