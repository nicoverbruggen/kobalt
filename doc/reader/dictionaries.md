# Dictionaries

- Hold a word to look it up in an installed dictionary. A full-width definition panel opens on the half away from the word. On a screen shorter than 3.4 inches, it can grow to 62% of the screen height when there is room beside the selection.
- Dictionary lookup accepts individual Han characters in Chinese and Japanese text, including vertical Japanese text. It uses Unicode boundaries, not a Japanese morphological dictionary, so it does not infer compound words.
- Hold a word in a definition until it is outlined, then release to look it up in the same sheet. Tap Back to return to the previous definition, with its page and word selection restored. The original book selection stays in place while you move between definitions.

- If the page or text layout changes during a hold, Kobalt discards the old lookup target.
  - The long hold does not turn a page or open the reading menu; release and hold the word on the new page. A decoded image that leaves the text layout unchanged preserves the hold and any word selection already in progress.
  - Short taps and swipes keep their normal navigation behavior during page updates. Cancelling the contact prevents later lookup and navigation from it.

## Downloaded dictionaries

- Dictionary downloads are disabled on Kobo, and its settings omit the Lookup tab.
  - Kobo lookup uses Nickel's installed dictionaries, including dictionaries in `.kobo/custom-dict`. Standard and custom dictionaries remain separate choices when they share a language suffix.
  - For books in Nickel's library, Nickel chooses the default dictionary. For an EPUB that only the Standalone Library knows about, Kobalt uses the first installed dictionary that matches the book language, or the first installed dictionary if none matches. This also works for books in `.adds/kobalt/books`.
  - A dictionary you select for the book takes precedence. Kobalt does not add the book to Nickel or change Nickel's settings.
  - Custom choices keep Nickel's custom label and are saved by file path, so installing or removing the standard dictionary does not change the selected custom dictionary.
  - Lookup uses the installed entry shown in the selector even when Nickel lists an uninstalled standard dictionary with the same language suffix. The Kobo reader does not start the download manager.

- Kobo prepares the indexes in `.adds/kobalt/dictionaries` the first time it opens or preloads a book after startup or USB storage access.
  - Unpack matching `.ifo`, `.idx` and `.dict.dz` files there, with optional `.syn`, `LICENSE` and `ATTRIBUTION` files. Subfolders are supported. The supported format is StarDict 2.4.2 with `sametypesequence=h`. Valid dictionaries appear alongside Nickel dictionaries in the lookup selector.
  - After changing files over USB, disconnect and open a book. If you change files without USB, restart Nickel to rebuild the indexes. Kobalt writes derived indexes beside the dictionary files and refreshes them when file sizes or modification times change. Invalid dictionaries are omitted. No folder setting or download is required.

- Kindle uses the current connection for catalogue downloads, including USB networking. If the download cannot connect or loses its connection while Wi-Fi is offline, choose **Turn on Wi-Fi and download** to retry. If you dismiss the Wi-Fi prompt, a late reply cannot start the download or close a new prompt. Kobalt leaves airplane mode on. If Kobalt turns on Wi-Fi, it leaves it on after the download or cancellation.

- PocketBook scans `applications/kobalt/profile/dictionaries/` when a book opens. Use the same StarDict files as on Kobo. Installed dictionaries work offline. For catalogue downloads, PocketBook opens its Wi-Fi prompt when a connection is needed.

- Android also accepts user-supplied dictionaries through [Resource Folders in Library](android.md#resource-folders). These remain separate from downloaded dictionaries.

- On desktop, Android, Kindle and PocketBook, open the Lookup tab below Styling in settings to install and remove downloaded dictionaries from one paged list.
  - Dictionaries for the book's language appear first, followed by other languages. Monolingual dictionaries come before translations. Get opens a confirmation with the dictionary name, download size and license. Download starts the transfer; Cancel leaves it uninstalled.
  - The circle beside Stop fills as the dictionary downloads. It starts again for each installation step. **Extracting…** shows progress through the files. **Indexing…** shows progress through the words and inflections. You can stop either step.
  - Section headers have a gray background, and a divider separates the storage footer. Remove asks for confirmation before deleting an installed dictionary. Get becomes available again when deletion finishes. Open readers that use the same dictionary folder pick up installs and removals.
  - The footer shows space used and available. The catalogue contains the dictionaries from DanielGregorini's [koreader-dicts](https://github.com/DanielGregorini/koreader-dicts) release v1.2.0. Downloading requires an internet connection.

- Downloads run in the background and can be cancelled.
  - Kobalt checks the release's SHA-256 digest before installing. Failed or cancelled installs do not become available for lookup. Licenses and attribution stay with the downloaded files on user storage.
  - Lookup shows the source project names from the archive metadata in one line below the definition. The line shortens with an ellipsis if it does not fit.

- Definitions can open in an anchored card on e-readers six inches and larger. Cards use the available width on readers under eight inches when they fit above or below the selection. Phones and smaller devices use the full-width panel. Use Expand panel or Collapse panel to switch sizes where both are available. Kobalt remembers the last size for both dictionary lookups and footnotes. Use the page arrows to read a longer entry. Both sizes offer editing, dictionary choices, search and My Words.
- Tap the lookup word or the pencil beside it to edit the query. The standard panel has an Edit lookup action.
  - The sheet moves above the platform keyboard and keeps the definition visible. Edit the query in its existing header, keeping the heading’s typeface and size. A hint below the field explains the action.
  - The check mark or Return updates the lookup in the selected dictionary. Blank queries cannot be submitted. X or Escape cancels editing and keeps the current definition. Editing does not change the selected passage or reading position.
  - Tap the page outside the lookup to dismiss it. Closing the lookup, hiding the reader or selecting another passage discards an unfinished edit.

- Tap the magnifying glass or choose Search in book from the More menu to search the current book.
  - The search field contains the current lookup word or phrase, including a submitted edit, and results load without opening the keyboard. Cancelled edits keep the previous lookup term. Search in book is hidden while editing.
  - On devices with a browser, More also offers Search the Web and Search Wikipedia. Search the Web uses the provider selected in Settings > System > Dictionary and defaults to DuckDuckGo Lite. Search Wikipedia uses the English edition. Both open the lookup word or phrase in the browser. Narrow panels also use More. Where these actions have separate buttons, they use compact cells.
  - On Kobo, both actions open a browser pop-up. Tap the close button to return to the dictionary panel and its selected word.
  - The dictionary's name wraps or shortens before the lookup word does. The action is available even when no definition was found. Selecting a result and Return to original position use the normal book-search controls.

- The lookup selector uses the same dictionary names and order. Tap the language icon with the down arrow in the header to open the choices. The button reserves space for the icon and arrow and keeps the same width for every dictionary and language.
- The list marks the current dictionary. **Built-in** groups the dictionaries from the device's reader, including custom Kobo dictionaries. The book's language does not affect this heading. Kobalt lists StarDict dictionaries separately.
  - The list overlays the definition without changing its layout or page count. The definition pager is hidden while the list is open, so only the selector pager is visible.
- Kobo entries with multiple parts of speech retain separate headings and definition lists. Lookup first uses an installed dictionary for the book's language, with monolingual dictionaries first, then platform dictionaries, then installed dictionaries for other languages.
- The dictionary chooser uses compact rows in two columns with a vertical divider when the screen is wide enough.
  - Narrow screens keep one column. Language headings span both columns, and the chooser opens at the selected dictionary. Choosing another dictionary applies to that book. The choice is saved with the book and restored on reopening.
  - If the dictionary is unavailable, lookup uses automatic selection. Removing the chosen dictionary restores automatic selection. The StarDict reader uses the supplied inflection index and reads compressed definitions as needed.
  - It prefers exact spelling before a case-insensitive match, so an uppercase acronym does not replace a matching lowercase word. Kobo's built-in dictionaries are kept.

- My Words saves lookups that have a definition when automatic saving is enabled.
  - The book and checkbox button shows whether the current word is saved. Tap it to save or remove the word.
  - A brief message with a triangle pointing to the button confirms “Added to My Words!” or “Removed from My Words” after the change succeeds. It appears above the button when there is room, and below it otherwise.
  - Its triangle overlaps the button bar. On a narrow phone, these actions are in the lookup menu, and the message points to its menu button. Disabling My Words hides both actions and stops automatic saving. Existing saved words are kept.

- My Words opens with larger word labels in the reading typeface. The word view uses two columns when the screen has room for both at your interface text size, and one column otherwise.
  - Tap a word to open its definition, context and removal controls. Tap the list icon beside Sort for the detailed list, then the grid icon to switch back. The Words tab and All books share the choice while the reader is open.
