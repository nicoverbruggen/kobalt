# Library

The library is the starting screen on Android and in the desktop app.

## Recent books

When the reader supports book switching, the reading menu shows **Recent books**, by default, even with no previous books. To hide it, check Recent books in Settings > System > Hidden features. Tap the books button to see recent covers and titles. The panel shows as many books as fit in one row. Wider screens show more books. Dotted outlines mark unused spaces. If no other books are available, the panel shows a message instead. Tap a cover to resume that book. To close the panel, tap the books button again or tap outside the panel.

If the button is enabled, Kobalt displays the first page and then prepares one row of titles and covers in the background. If you open the panel during the check, it shows the results as soon as the check finishes. Kobalt keeps local titles and covers in memory while the book stays open.

Kobalt refreshes the list after a Library change or a removal. On Kobo, a sync or USB storage change also refreshes the list from My Books the next time you open the panel. Kobalt checks document provider access each time you open the panel.

Press and hold a cover and choose **Remove** to remove a book from Recent books. This does not delete the file, change the Library order or reset your reading position. Opening the book again adds it back.

When you open a book from My Books on Kobo or Tolino, Recent books uses Nickel’s reading history. It lists EPUB and KEPUB books, including books you read with the built-in reader. It skips the current book, previews, unavailable files and Adobe-protected books. Removing a book from the panel leaves My Books unchanged.

On Kobo, a lock marks a downloaded Kobo-protected book that needs the built-in reader. Tap its cover to open it in Nickel for this reading session. Your default reader stays the same. Kobalt checks the selection before it closes your book. If the check fails or you cancel the save, you keep reading the current page. Nickel can still ask you to confirm access.

On PocketBook, open a book in Kobalt from Home or the PocketBook Library. Recent books uses the active PocketBook profile. It lists available EPUB and EPUB3 files in reading order, newest first. It skips the current book and hidden books. Removing a book from the panel leaves PocketBook’s history unchanged.

Kobalt uses PocketBook’s thumbnail whenever it can read it. Otherwise, Kobalt reads the cover from the EPUB in the background and saves a thumbnail for later use. If neither source provides a cover, Kobalt shows the title on a plain cover.

When you use Kobalt’s Library, the panel lists the most recently opened books in that Library, newest first. It skips the current book, hidden books, books marked unread and books you have never opened. Hide finished books applies here too. On Kobo, the panel can also include locked books from My Books within the current Library folder. These books do not appear on the Kobalt shelf.

The Library checks files in the background, newest first, until the row is full or it runs out of candidates. A missing file, a directory or an unavailable document makes room for an older book. A missing local file leaves Recent books until you open it again. A document that temporarily loses access can return when access is restored. On Android the check uses the document provider even if the cached copy still exists.

On Kobo, Recent books uses the grid cover from My Books when available. For a local book, Kobalt can also use its own Library cover. If no cover is available, the panel shows the title on a plain cover.

If you open a new text document from My Books while Kobalt Library is scanning, it appears in the Library’s Recent books once indexed. An unfinished document also appears on Home. This applies to documents in the active Library folder.

When you switch to a title in My Books from a local document or another My Books title, Kobalt finishes any save prompts and keeps the previous page visible until the next book appears. The [normal loading screen delays](opening.md) apply. Cancel during loading leaves the previous book closed. With Show Kobalt Library on, Cancel during a switch returns to the shelf without showing the Kobo menu. With it off, Cancel returns to Nickel. Kobalt keeps its reset controls on a hidden page for the next opening when Nickel allows it. If Nickel needs to show its own authorization prompt, Kobalt releases the page.

The reader checks the selected book again before closing. If it is unavailable or the user cancels a save prompt, the current book stays open. After saving and closing, the host checks the selection once more. If a switch fails after the old reader closes, Kobalt uses the reader’s Back destination. Cancelling an initial opening returns to its source, even if the reader would have a different Back destination.

## Library views

- The Library shows books in the folders you add and books opened individually. On Kobo and Tolino, turn on [Show Kobalt Library](#kobo-and-tolino) to add a tab. On PocketBook, choose **Applications > Kobalt > Try Library** to browse the shelf for this session. Closing a book opened this way returns to the shelf. An update resumes the session. To open the shelf on every launch, turn on **Show Kobalt Library** in **System Integration** from the launcher or **More > System Integration** in the Library. The default EPUB reader is a separate choice. Opening an EPUB from PocketBook Home or Library still opens that book directly. With Show Kobalt Library on, the Library button closes it and opens the shelf.
  - On PocketBook, press physical Home in any book. With Show Kobalt Library off, tap **Back** in a book opened from PocketBook to return to Home. In Kobalt Library, choose **More > Home**. Returning to Home saves the displayed page and keeps the reader open while the task stays alive. Returning to the same unchanged book resumes that page. If PBReader moved to a different passage, Kobalt follows it in the live reader, including a move backward. Kobalt reopens the book if it cannot locate the passage exactly or the file or profile changed. Choosing a different book closes the current one first. Home uses the KOSync close setting. Only closing the book can show the finish prompt. You can still close the task from the system task manager.

- On PocketBook, the Library scans the internal books folder and supported files at the root of a mounted SD card (`/mnt/ext2`) and in its subfolders. The scanner skips hidden files, hidden folders and symbolic links. After inserting a card, choose More > Rescan books. Scanning with the card removed keeps its catalog entries.

- On first use, the library header stays visible above a compact empty state with Open a single book and Add folder. Sorting, view choices and paging stay hidden until books or a folder are added.

- On Android, Add folder opens the system folder picker.
  - Kobalt keeps read access to the folder after restarts and reads its books in place, including subfolders. Hidden folders and files are skipped.
  - Opening a library book copies only that book into a cache in app-private storage; the copy of the previous book is deleted. Android reuses the cached book when its size and modification date match the folder scan.
  - A missing date forces a fresh copy.

- On the Mac, File → Add Library Folder also adds a folder. The Folders screen pages long folder lists and the controls below them. Its arrows and hardware page buttons wrap between pages.

- Choose **More > Settings** to change reader preferences without opening a book. Close Settings to save your changes and return to the Library. Sync account changes take effect immediately. Sleep and power-off previews use a sample cover and reading progress. On Kobo, Page and Overlay use the cover instead of capturing Library Settings while it is open. Open a book to sync its progress, reset its text settings, hide it during sleep or move a sleep status for that book only.

- The header shows Library and the number of books, with Search and More cells.
  - The Library is the root screen and has no Back cell. Below it, the sort caption opens the sort and filter choices, and three cells switch between the views: Home, List and Cover grid.
  - The view is one setting for the whole library, and Cover grid is the default. The sort applies to List and Cover grid; on Home the caption reads Now reading and opens nothing. Views show pages, not a scrolling list.
  - On a phone in landscape, List shows two columns with up to two rows per page. Books run from left to right, then top to bottom.
  - A centered card taller than the screen, as on a phone in landscape, keeps its first row and its buttons and pages the rows between them. The pager turns them, and a horizontal swipe or a hardware page button does the same.

- Home shows only the books in progress, as large covers from the top of the page, the most recently opened first. Under each cover, the bar and the percentage show how far it is read. If the Library has books but none are in progress, tap Browse all to open the cover grid with all books visible.
- List shows one row per book with a large cover, the title, the author and the series. A long title can use two lines when there is no series or availability label. The right column shows the percentage read with a bar, New or Done.
- Cover grid shows only covers, in 2:3 cells.
  - A book in progress has a thin outlined bar under its cover that shows how far it is read. A finished book has a full bar with a check mark. Cover size, in the sort and filter choices, sets a target width: Small, Medium (the default) or Large.
  - The grid uses the nearest whole number of columns and rows for that width, and covers shrink a little to fill the page both ways. Medium shows 4 by 3 covers on the 6- and 7-inch previews.
  - Long-press a cover to see its title and author.
- The Library and reader header use the EPUB package direction for titles and authors. Each title or creator can override the direction. An automatic direction follows the first strong character. This does not change the order of pages.

- Sort by Recently opened, Recently added, Title, Author or Series.
  - The series comes from the book's EPUB 3 collection metadata or Calibre's series tags. Titles and authors sort without case or accents, and numbers in titles sort by value.
- Show offers All books or Hide finished.
- Search filters the current view by title, author and series, without case or accents. The header shows the match count. Tap Show results on the Kobalt keyboard to see more books without clearing the search.
- On a screen shorter than 3.4 inches, such as a phone in landscape, Sort by, Show and Cover size stand side by side in their own columns. They also do this on a taller screen when one column does not fit, such as a 6-inch Kobo in landscape.
- Each view shares the space a page cannot use equally above, between and below its rows, so pages look the same on every screen size.

- Tap a book to open it; a pressed cover gets a heavy frame and a pressed row turns gray.
  - Long-press a book for Cancel sync or Start reading. For local books, the menu also offers Mark as finished, Mark as unread and Remove from library. For Kobo and Tolino books listed in My Books, use My Books to change their status or remove them.
  - Mark as unread returns a book to Not started, clears its book-specific settings and restarts it at the beginning. Bookmarks and annotations stay saved. On its next opening, the book uses the current text defaults, including inherited settings when enabled.
  - On Kobo, marking a book unread in Nickel also clears Kobalt’s saved settings and position when it is next opened. The removal question names the book.
  - It does not delete a book file in a folder, and the book comes back when the folder is scanned again. On Android, removing a book opened on its own deletes Kobalt's copy of it. Reading progress stays on the device.

- A book that was opened on its own stays in the Library when its file is gone, for example on a USB stick that is not connected. It keeps its progress and gets the label Unavailable. Kobalt checks this on every scan and removes the label when the file is back. Books in Library folders follow the folder scan instead.

- A book is Reading after it was opened, and Finished when the reader saved it as finished or it was marked as finished.
  - Progress comes from the reader's saved page when the book closes. The Library shows main-text progress. It counts the page on screen and rounds the percentage down.
  - For example, page 1 of 83 shows 1%, page 82 shows 98%, and page 83 shows 100%. A one-page book shows 100%. When the book has main-text boundaries, progress is 0% before the main text and stays at 100% after it.
  - The Stats scope setting affects Stats and the sleep screen. The Library keeps showing main-text progress. Chapter percentages use the same rule within the chapter. Progress bars use the corresponding fraction. Reflow can change percentages because it changes pagination.
  - Existing Library percentages update when each book next saves its position.

- More opens Add folder, Open a single book, Library folders and Settings.
  - Android also offers [Resource Folders](android.md#resource-folders) for dictionaries, fonts and custom icons.
  - Settings > About shows the version, Qt version, build identifier and acknowledgments even in an empty Library. Back returns from a license to the projects, then to About. Close Settings to return to the Library.
  - Tapping outside closes the menu without opening a book. Library folders lists each folder with its number of books. Remove a folder to take its books out of the library; the files and reading progress stay on the device.
  - Check for new books at start is on by default. Rescan all folders checks every folder now. With no folders, Check books checks individually added books. The button is hidden if there are no books to check.

- The first scan of a folder reads the title, author, series and cover of each supported book. When a provider has no cover, Kobalt draws a title card.
  - Later scans compare file names, sizes and dates, and read only new or changed books. After a metadata update, Kobalt reads folder books and individually added books again in the background. A complete folder scan removes entries whose files are gone. If Kobalt cannot list a folder or one of its subfolders, it keeps the existing entries until the next complete scan.
  - Folder scans skip unreadable files and books that require the built-in reader. While a scan runs, the sort caption shows the number of books found, with the six-square loading indicator, and the library redraws at most once a second.
  - The library catalogue is saved in `kobalt.sqlite`, with cover thumbnails in `library-covers/`. Library preferences stay in `reader-settings.json`. Existing `library.json` catalogues are imported and retained under `migration-backup/`. Damaged or unsupported catalogues are preserved and block saves until the problem is resolved.

- List rows share all the space between the view toolbar and the pager, without the cover grid's top gap. Rounding is distributed across row boundaries, so no strip is left below the last full row.

- The library follows the reader's dark mode setting.

- On Android, the Qt window and activity both use edge-to-edge layout. The activity reports its surface bounds and visible system-bar and cutout insets together. The Library reserves this space on cold launch as well as after closing a book. Showing or hiding the bars updates the content area even when the screen dimensions stay the same.

## FictionBook and plain text

Open `.fb2`, `.fb2.zip` and UTF-8 `.txt` books from Kobalt Library. Extensions are case-insensitive. A compressed book must contain exactly one FB2 file. Kobalt reads it without changing the archive. Ordinary `.zip` files are skipped.

FictionBook supports UTF-8 and XML that declares Windows-1251. The Library uses the embedded title, authors, series and cover when available. Section titles appear in Contents. The Library uses the filename for plain text and for books without a title.

Kobalt can open large FictionBooks a chapter at a time. It checks the source each time you open it. Kobalt keeps converted chapters and images in the same disk cache as parsed EPUBs when space permits. If the cache is cleared or the book changes, Kobalt converts it again. Conversion needs free storage even when the result is too large to keep. A very large image, table or deeply nested section can still exceed the reader’s limits.

Plain text uses whole-book layout and must fit in available memory. Kobalt saves reading positions and annotations for both formats in its own profile.

## Markdown

On Kobo, Tolino, PocketBook, Kindle, Android and desktop, open UTF-8 files with a `.md` or `.markdown` extension from Kobalt Library. Letter case does not matter. The Library uses the file name as the title. Blaze reads the document in memory and builds the table of contents from its headings. Android copies individual imports to private storage. Kobalt does not create an EPUB or register Markdown files with the device library.

Kobalt keeps your Markdown position and annotations in its profile. Both the Markdown source and its rendered HTML must fit in the reader’s memory budget. Empty files, invalid UTF-8 and binary files are unsupported.

## Transfer Books

- On Kobo and PocketBook, [send books from a browser](../guide.md#send-books-over-wi-fi) while Wi-Fi is connected. Each session has a new link and code. Kobalt uses one listener. It tries port 80 with existing permissions, then 8080, then a free port. Use the address as printed or scan the QR code. The receiver closes after ten minutes without activity, even when a browser is still checking the connection.
- On Kobo and PocketBook, Kobalt checks whether **http://kobalt.local** is available on the current Wi-Fi network. The shortcut appears with the correct port after Kobalt claims the name. It lasts only for this session. If the name is taken or your network or computer does not support multicast DNS, use the numeric address. Either typed address opens **Connect to Kobalt**. Type or paste the four-digit PIN, including any leading zeroes, then select **Connect**.
- A green dot means connected. Amber means the browser is trying to reconnect. Transfers pause while offline. If the dot turns red, check the network and the reader. When you end Wi-Fi Transfer or the session expires, connected tabs show **Session Ended** and stop reconnecting. If the network drops before the message arrives, the tab can only report a disconnection. A new session requires pairing again. The transfer list distinguishes sent, skipped and failed books.
- Books go to `Books/Kobalt/` on internal storage. On Kobo, a private shelf in **Kobalt Library** receives books in `.adds/kobalt/books/` and refreshes only in Kobalt.
- You can send unprotected `.epub`, `.kepub.epub`, `.epub3`, `.fb2`, `.fb2.zip`, `.txt`, `.md` and `.markdown` files. A FictionBook archive must contain a single FB2 document. Nickel's converted `.txt.epub` files need their original chapter paths and are excluded. Within one session, Kobalt compares completed uploads and skips identical copies even if you rename them. If a different file has the same name or you start a new session, Kobalt adds a number before the extension. The original book and its reading position stay intact.
- Anyone paired during the session can save completed books, including earlier ones. Choose **Download books** to browse **Books** and its subfolders, or the transfer folder if Books is unavailable. A private Kobo shelf only shares its own books. Hidden entries, links and temporary files are excluded.
- **Download folder (.zip)** saves the current folder and its subfolders, including books on other pages and outside the current search. From **Books**, this downloads the entire shared library. To choose several folders at the same level, use **Select folders**, check them across pages, then choose **Download ZIP**. The ZIP keeps the folder names and original files. Switch from **All books** to **This folder** to see these controls.
- Kobalt streams one ZIP at a time directly to the browser. Keep the session open until the download finishes. Cancel in the browser’s downloads list. If a book changes or cannot be read, the download stops and the page identifies the book. Refresh the folder and retry, or select other folders.
- Search the current folder or choose **All books** to search across folders by filename, title or author. Sort by name, modification date or size. Pages show 50 entries by default, with 25 and 100 also available.
- **Show covers** starts off. The list uses existing metadata and cached thumbnails without opening books or generating covers. The download button checks the selected book and sends its original bytes without changing reading progress or removing anything.
- For the public Kobo folder, the list can also use My Books titles, authors and existing grid thumbnails. Private shelves skip My Books entirely.
- On PocketBook, the list can use PocketBook Library titles and existing firmware or recent-book thumbnails. Books missing from the index still appear by filename.
- **Terminate** asks you to confirm before stopping the current upload and ending Wi-Fi Transfer. Choose **Cancel** or go back to keep uploading. Sleep, USB storage access and a change of network also end the connection. Completed books stay on the device. Start a new session to retry an interrupted book.
- **End Wi-Fi Transfer** closes the receiver and asks Nickel or PocketBook to scan for completed public books. The open Kobalt Library checks for changes even if automatic checks are off. A successful upload means the file was saved. The device library can take longer or skip a book if its format or folder is excluded.

## Kobo and Tolino

- In Settings > System, turn on **Show Kobalt Library**. The tab appears the next time you see the navigation bar. You can hide it without closing your book. This choice is off by default. It leaves **Open books automatically in Kobalt** and the long-press reader choice available. Your previous Library visibility setting carries over.
- For a book already in My Books, Kobalt asks Nickel to authorize the same volume and uses the same progress and reading session as an opening from My Books. The Library shows Nickel’s reading status and most recent reading date. Manage these books in My Books.
- Files outside Nickel’s catalogue open directly. Kobalt keeps their progress locally. Hiding the tab leaves your reading data intact.

- Nickel's navigation bar gets a Kobalt tab before More, with Kobalt's mark drawn on the canvas and in the ink colors of Nickel's icons. Kobalt adds the tab after NickelMenu applies its tab settings, including when More is hidden. If Kobalt cannot add its tab, books can still open in Kobalt from Nickel.
  - Tap the tab, then **Open Library**. The tab uses Nickel’s navigation and shares its status bar and controls.
  - Another tab shows that tab's page again. Nickel's own views, such as its settings, the USB screen and the sleep and power-off view, cover the panel as they cover Home.

- Kobalt Library opens as a full-screen page in Nickel. Local documents open inside that page. For a book from My Books, Kobalt closes the shelf before it asks Nickel to open the book. Kobalt keeps the same page while it opens the book and when you return to the shelf. If Nickel needs to show an authorization prompt, Kobalt releases the page. The USB and sleep screens can cover the page. See [Nickel views and display](../nickel-views.md).
  - A firmware without the functions for that page does not open the library. Firmware 4 and 6 have them.
  - Kobalt uses the screen density of the device for the Library and for the default text size in a new book. It keeps existing text size choices.
  - Each time the Library opens or rescans, Kobalt checks `.adds/kobalt/books` first. If it finds at least one readable book there or in a subfolder, it scans only that folder and its subfolders. My Words in the Library shows words from that folder. There is no setting to turn this on.
  - Remove the last readable book to return to the usual Library on the next scan. Kobalt keeps the progress, marks and covers of books outside the folder while they are out of view.
  - File scans skip hidden folders and symbolic links. The normal shelf also uses Nickel’s catalogue to find available downloads. A native provider must accept books that require one. Unavailable downloads and previews are excluded.

- With Show Kobalt Library on, the reader’s Library arrow returns to the shelf for local documents, My Books titles and books opened directly from Nickel. Turn the setting off to return to Nickel instead. When you close a local document, the Library can appear before the save finishes. Kobalt waits for that save before opening another book. Choose More > Exit Kobalt to return to the tab.

- On supported firmware, the open Library holds Nickel's silent Wi-Fi connections off, including while you read a local document. It lets Nickel reschedule automatic sync before Nickel starts waiting for a connection. If either firmware hook is unavailable, Nickel keeps its usual behavior. Nickel usually connects after every wake and for image downloads, and it can sync on that connection. Kobalt's own connections still work, such as KOSync and a page that opens in the browser. Opening a shared book or exiting the Library ends the hold.

- A shared book keeps its exact Nickel ContentID. For a local document, the identity is a literal `file://` path.

- Sleep and power-off while the library shows draw the [sleep screen](sleep.md) that Home gets, for the library's most recently opened book instead of Nickel's last-read book. The title, author and progress come from the library.
  - For a book in My Books, Kobalt uses Nickel’s full-size cover when available and the shelf thumbnail otherwise. For a local book, Kobalt reads the cover from the book.
  - Before you open the first book from the library, the sleep screen shows Kobalt’s logo with the status bookmark. It uses black on white while asleep and white on black when powered off. This screen does not follow the sleep style.
- A book from the library shows its own sleep screen, as when opened from My Books. USB and power-off close a book from the library and save the library first; sleep keeps it open.
- While the library shows, Nickel's own dialogs, such as the USB connection question, open above it, as they do above an open book, and Nickel's screen does not draw through it. Sleep goes straight from the library to the sleep screen, and wake straight back.
