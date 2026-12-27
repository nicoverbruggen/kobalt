# Bookmarks and annotations

## Bookmarks

### Custom pin icons

- To add a custom pin icon on Kobo, create `.adds/kobalt/userdata/custom-pins/` and copy SVG files there over USB.

- On desktop, use `custom-pins/` under the app's existing profile directory.
- On Android, choose the icon folder in Library > More > Resource Folders. See [Android resource folders](android.md#resource-folders).
- Tap the question-mark button at the right of the pin editor heading for platform-specific instructions. If files fail to load, a warning replaces that button.
  - Tap it to see up to five failed filenames and a count of any others. The failed-file list also has a Help button. The picker uses one grid with shared dividers. Close and reopen the book after adding or replacing files.
- The pin editor uses one list, with custom icons first in filename order, followed by the built-in icons. Previous and Next page through the combined list.
  - A removed or renamed icon displays a pin in the shortcut bar and a selected question-mark placeholder in its pin editor. The placeholder identifies the missing filename. The bookmark keeps its name and position. Keep the same filename to replace an icon.

- Use a simple silhouette with a `viewBox`.
  - Kobalt preserves its proportions, renders it with the same LunaSVG library on each host, and uses its transparency as a mask in the current theme's ink color. Source colors become one color.
  - Transparent holes remain transparent; a white filled background becomes solid ink, so remove it before copying the file. Each file must be at most 16 KiB.
  - Filenames must start with an ASCII letter or digit, contain only ASCII letters, digits, underscores or hyphens, and end in lowercase `.svg`. The basename permits at most 44 characters. Up to 120 valid icons are available, sorted by filename.
  - Keep the folder small: discovery stops after 256 entries.

- Supported elements are `path`, `rect`, `circle`, `ellipse`, `line`, `polyline`, `polygon` and groups, with basic fill, stroke, opacity and transforms.
  - Titles, descriptions, classes, accessibility labels and data attributes are ignored. Expand text and references into paths before copying. CSS and `style` attributes, gradients, clipping, masks, filters, images, references, scripts, animation and XML document types are rejected.
  - The limits are eight nested elements, 128 elements, 4,096 characters per attribute and coordinate magnitudes up to 10,000. The `viewBox` width and height must be from 1 to 4,096. Each icon permits at most eight transform operations.
  - Before rasterization, the renderer's transformed ink bounds must be finite and within 4,096 pixels of the origin at the fixed 96-pixel render size. Empty and invalid files are skipped without changing the originals. The picker reports skipped files or a truncated folder.
  - This subset is intended for small icons, not general SVG artwork.

### Bookmark actions

- Tap the top-right area of the page, covering the rightmost 33% of its width and 120 pixels in height at 300 ppi, to bookmark the page or to remove its bookmark. A link in that corner still opens.
- A bookmarked page shows a ribbon at the top: with a header it hangs just left of the top-right slot and runs a little past the strip, and without a header it is shorter and stays in the top margin.
  - Named and pinned bookmarks keep their positions after reflow. With no saved bookmarks, the first tap is available as soon as the reading page is ready after opening or reflow.
  - When a layout change puts several unnamed, unpinned bookmarks on one page, they become one at the page start with the oldest date. Kobalt skips this merge while CrossPoint bookmark sync is active.
- The bookmark icon next to the menu button opens Bookmarks, sorted by page: each row shows the chapter, the page, the page's first words and the date.
  - Screen readers announce the page, the chapter or pin name, and a short excerpt for each bookmark or annotation. The row's action button also announces the passage.
  - Opening Bookmarks while a bookmark is saving keeps the list open and shows the new row when saving finishes. Saving a bookmark does not change the selected Annotations tab. An open Bookmarks list updates its page numbers when a layout change finishes.
- A row goes to its page and saves the passage you left, as an internal link does.
  - Open the reading menu to return to that passage. Bookmark and link jumps share the same return history, so repeated returns retrace multiple jumps. Completed jumps refresh the reading text, header, footer and bookmark ribbon together without a page-turn animation.
  - Page turns and layout changes keep the saved passages. A failed jump or a jump to the current position adds no return entry.
- The bookmark button at the top right of the Bookmarks tab offers Bookmark current page or Remove bookmarked page. Each row's … menu offers removal with confirmation. The page corner and the current-page action also ask before removing a named or pinned bookmark. Removing a pinned bookmark removes its shortcut.
  - If several bookmarks share the current page, tap the page corner or the bookmark button in the Bookmarks tab to see the first match in the list. Use the … menu on the row you want to remove.
  - If Kobalt is still finding the pages of saved bookmarks, the menu shows Finding pages… until the current page action is ready. You can dismiss the menu while you wait.
- Opening a bottom navigation tab closes Bookmarks and opens that tab. Annotations comes before Bookmarks in the shared menu. When both tabs are enabled, the menu opens Bookmarks unless the book has highlights and no bookmarks. In that case it opens Annotations. Both headings use the same Kobalt typeface as Chapters.
- The Text tab shows Aa in the selected reading font, including pending font changes. Opening Bookmarks from Settings, Text or Layout applies the pending changes first. If saving settings fails, the current panel stays open and shows the error.

- The Bookmarks toolbar shows a bookmark with a plus to add the current page, or a crossed-out bookmark to remove it. List rows, their trailing action buttons and popup-menu actions use gray press feedback. Selected rows and tabs keep their active styling.
- Open a bookmark row’s … menu and choose Pin bookmark to give it a name and icon.
  - The icon picker offers four pages of twelve choices, in three rows of four. A screen shorter than 3.4 inches, such as a phone in landscape, shows one row of six per page, on eight pages.
  - When the on-screen keyboard leaves too little room, the editor hides its title and keeps the name field and its buttons. Previous and Next change the icon page without changing the current selection. Editing a pin opens the page containing its icon.
  - Tap the name field to show the keyboard. Done returns to the icon choices; Save stores the name and icon.
- Save adds it to a floating capsule centered vertically near the right edge between the toolbars.
  - Shortcuts stack vertically, with one outer border and short dividers between icons. The capsule has rounded ends and a gap from the screen edge. It grows to fit the shortcuts.
  - When the shortcuts cannot stack at a usable size, as on a phone in landscape, they use separate capsules with a gap between them. The columns have nearly equal numbers of shortcuts and are centered between the toolbars.
  - The gap shows the reading page.
- The bar appears when the reading menu is open and no panel is open.
  - Stats also shows shortcuts in the space above its chart. On short screens they use one column beside Stats instead. Both layouts show as many pins as fit at the usual button size, in book order.
  - Open Bookmarks to reach any pins that do not fit. This also applies when Stats is the default menu view.
  - If the device sleeps while the editor is open, the name and icon are still there after waking. Closing the book closes the editor without saving.
- Each book permits up to eight pins. Pinned rows show a pin icon beside the name. The shortcut tray uses each bookmark’s assigned icon and orders shortcuts by their position in the book.
- Tap a shortcut to jump to its saved passage. Moving between pinned shortcuts keeps the return destination at the reading location before the first shortcut. Return takes you back there; the next shortcut starts a new return point. Ordinary bookmark and link jumps keep their normal return history.
- For pinned bookmarks, the first action is Modify pinned bookmark. Use it to rename the bookmark or change its icon. Choose Unpin bookmark in the same menu to remove its shortcut and keep the bookmark. Choose Remove this bookmark to delete it after confirmation.

- Kobalt saves bookmarks separately from Nickel. On Kobo, it stores them in `.adds/kobalt/userdata/kobalt.sqlite`.
  - Kobalt identifies store books by their book ID. It uses a content fingerprint for sideloaded books, so moving or renaming a file keeps its bookmarks.
  - If you replace a sideloaded file at the same path, Kobalt can recover the bookmarks from the most recently saved version.
  - If Kobalt cannot read the bookmarks, it keeps the saved data intact and disables edits until you fix the problem and reopen the book. Opening Bookmarks or tapping the bookmark corner shows an error.
  - If a bookmark save fails, Kobalt shows an error and keeps the previous list and ribbon state. This also applies to automatic merges after a layout change and saves that exceed the 1 MiB storage limit.

- The [legacy JSON backend](../storage/annotations.md#legacy-json-files) looks up changed files with a disposable index in `annotations/.index/paths.json`, limited to 4 MiB and 10,000 book folders.
  - The first lookup in an existing library reads the book metadata to build it. Later lookups check the folder inventory and metadata file stamps, then read only matching books. Missing, invalid or stale indexes are rebuilt.
  - Deleting the index does not delete bookmarks.

## Annotations

- Bookmarks & annotations opens the shared list.
  - Book order is the default and orders annotations by their exact source position, including passages on the same page. The Sort button in the list header opens the shared choice dialog. Newest first and Oldest first order both tabs by creation time.
  - The choice is saved across books and restarts. Lists open on their first page in the selected order. Both lists use smaller chapter headings, a gap before the excerpt and up to two excerpt lines with extra line spacing.
  - Annotation excerpts use the saved color and shading, solid underline or dotted underline. Bookmark excerpts stay plain. Both tabs show the local creation date and time.

- Reading resolves only the saved highlights visible on the current page.
  - Opening the annotations list resolves the saved passages' page numbers and book order when needed. The list shows Finding pages… while that work runs, with the tabs and close button still available. Page turns keep resolved locations for the current layout.
  - Reflow invalidates those locations; recoloring or restyling a saved passage preserves them.

- Hold a word to select that word. A visible line break (`<br>`) separates words, even without spaces. Cancelling a contact cancels its pending hold, including in the library and font picker.
  - If a short tap ends before the hold threshold but the release arrives late, Kobalt clears any temporary word selection and handles the tap. It uses the press and release timestamps when both are available. Otherwise, the hold timer decides.
- In normal reading, releasing it opens dictionary lookup. The selection has an outline and adjustment handles. Moving during the initial hold keeps the original word.
- After release, drag either handle to select a phrase. Releasing a handle looks up the complete phrase in the selected dictionary, with line breaks and repeated spaces treated as one space. Lookup handles stay on the current page and do not enable highlight mode or save an annotation. Tap inside the selection for Dictionary and applicable link actions.
- Normal selection menus offer dictionary lookup, applicable link actions and Clear selection, without annotation tools.
  - Closing the dictionary with X or a tap outside the selection clears the entire lookup selection and its handles when highlight mode is off. The outside tap does not turn a page or open the menu.
  - If you open the reading menu before the dictionary appears, Kobalt cancels the lookup and clears the selection.
  - Closing the dictionary requests a full screen refresh.
- Enable highlight mode from the reading menu before selecting text to annotate.
  - Highlight mode also allows held selection and handle dragging across pages. Saving or clearing a selection keeps that mode active until you turn it off. Ordinary taps keep their page and menu actions. Ordinary swipes keep turning pages.
  - A short tap on a saved highlight does not edit it.

- Open the reading menu and tap Annotate beside Bookmarks to toggle highlight mode.
  - Enabling highlight mode closes the reading menu. Reopening the menu still uses the configured Stats or Navigate default view while highlight mode is enabled. The button stays selected whenever the menu is open while the mode is active.
  - Tap it again to leave highlight mode. Both changes close the reading menu and briefly show a centered indicator in the same style as brightness and warmth feedback.
  - The indicator shows On or Off with the annotation icon; Off adds a slash through the icon. It disappears after 850 milliseconds and does not intercept page input. There is no persistent instruction panel over the page.
  - In highlight mode, with only the reading toolbar open, long press exposed text to close the menu and start selecting in the same gesture. Keep dragging to extend the selection.
  - On Kobo, briefly tap the center of the reading page with two fingers to turn highlight mode on or off. On Mac, right-click the reading page to do the same.

- In highlight mode, hold a word to start selecting, then drag to extend. Hold a saved highlight to change it.
- By default, releasing a new selection, of one word or several, opens the selection menu.
  - The menu appears only after the finger lifts, never while it moves. Adjusting a handle closes the menu. It reopens 1.5 seconds after the finger lifts, unless a handle is pressed again first, after one full cleanup refresh of the screen.
  - Tap inside the outlined selection to open it sooner.
- Inter-word spaces select the preceding word.
  - Margins and paragraph gaps do not start selections. Handles drag immediately, in either direction and across each other. They remain usable while the mark choices are open; starting a grip drag closes the choices and keeps the selection.
  - Expanding requires dragging past the far edge of the added word. At a line boundary, dragging into the adjacent margin includes the first or last word. Off-page endpoints have no handle.
- Clear selection discards the draft. Tapping outside the menu closes it and keeps the draft. Swipes and hardware page buttons still turn pages.
- A highlight can cross pages within a section. Automatic handle dragging stops at EPUB spine sections, semantic sections and table-of-contents chapter boundaries. At those boundaries it selects the first or last word on the current page and ends the drag. Ordinary paragraph endings do not block continuation.
- When a highlight ends at the last selectable word on a page and the section continues, its end handle grows and shows an arrow in the book's forward page direction. Tap it for Adjust selection or Extend to next page. Adjust selection closes the pop-up and leaves the handles available to drag. Extend to next page turns the page and adds its first word to the draft.
  - If a saved highlight blocks the extension, Kobalt returns to the previous page, keeps your selection and shows a message.
  - If the highlight starts on an earlier page, tap the end handle for End selection at previous page. This goes back one page and ends the selection at its last word. The handle is a plain dot until the selection reaches a word that allows forward extension.
- With Immediately save highlight on, drag past the last word and hold for half a second to turn the page. Lift your finger, drag the end handle to the word you want, then tap Mark text. Lifting before the page turns saves the highlight on the current page.
  - If you already saved the highlight, hold the marked text and choose Adjust to use its handles.
- In highlight mode, drag either handle beyond the first or last word to turn to the previous or next page and continue selecting.
  - Each cross-page extension ends the drag at the last word of the previous page or the first word of the next page. Holding or moving the same press cannot turn another page or move that boundary.
  - Release and grab a handle again to continue adjusting the selection. An extension cannot cross another saved highlight.

- The start and end tokens are included, in either order.
  - Ending on a sentence's final word includes its terminal punctuation when the whole final sentence is selected. A sentence can end in a number, as in “Published in 1984.” A fragment keeps the exact word ending.
  - Kobalt omits automatic punctuation when an ellipsis, abbreviation, decimal or limited context makes the sentence boundary uncertain. A complete first sentence can include its attached opening quote or bracket when the matching closing mark is included.
  - A closing quote or bracket is included only when its opening mark is selected in that sentence. Automatic punctuation keeps pairs balanced. Moving a boundary recalculates punctuation from the chosen words. Saved highlights retain those chosen boundaries for later adjustment.
  - To choose an exact punctuation ending, tap the punctuation directly. Older saved highlights keep their exact boundaries until you choose a new boundary.

- The menu has no section headings. It uses a fine grid, with a thin divider between rows.
- Color swatches come first when available, as unlabeled circles centered in their row; their names are their accessible names.
  - With [CrossPoint annotation sync](sync.md#crosspoint-annotations), underlines sync as highlights. Kobalt keeps the local style. Grayscale readers show color names and a grayscale preview.
  - Shaded, Solid and Dotted samples follow in one row, without labels; their names are their accessible names. Each style stays on paper, and a small checkmark beside the sample marks the selected choice. The mark choices remain available on grayscale displays.
- Actions stay below the choices: Mark text, Add note and Clear selection for a draft, Apply changes, Add note or Edit note, and Discard while a saved highlight is adjusted, or Apply changes, Add note, Adjust, Look up and Delete for a saved highlight without a note.
  - Every menu keeps one order and leaves out what does not apply: save, note, color, adjust, look up, follow link, then the action that discards. Add note or Edit note while adjusting applies the new range first, then opens the note.
  - The dictionary action is called Look up in every menu. Four actions share one row when their labels fit, and form two rows otherwise. There is no Dismiss button; tap outside the menu or press Escape to close it.
  - Action cells place their icons above full labels at the same text size as the style samples. The selected style is checked.
- Color displays offer Yellow, Green, Blue, Pink and Gray above the style samples, with a divider below the palette. Changing a choice updates the samples without saving. Mark text saves both choices and dismisses the menu. New highlights use the last saved style and color, initially Shaded and Yellow. Underlines and dotted underlines use the chosen color.
- Immediately save highlight is off by default. Turn it on in Settings > System > Nitpicks > Controls to save a new highlight when you lift your finger. This uses the last saved color and style and skips the selection menu, including in Quick annotation mode. If you hold past the last word to turn the page, the selection stays open until you save or clear it. To adjust a saved highlight or add a note later, hold the marked text in annotation mode.
- Grayscale devices omit the color picker, draw shading in gray and use black or white underlines. They preserve stored colors. Outlines mark only the draft being adjusted.
- A long press on saved text opens that highlight’s actions only in highlight mode. Outside highlight mode, it looks up the selected word. In highlight mode, selection handles stop before another saved highlight, including when dragged beyond it. Adjust changes the saved passage without allowing it to overlap a different highlight.
- Tapping outside the menu, including on the selected text, dismisses it without turning a page or opening the reading menu. In annotation mode, the draft and its choices remain available. Outside annotation mode, dismissal clears the word selection. A failed save keeps the draft for another attempt. Annotation mode stays active after saving.

- Saved highlights are local to Kobalt.
- Open Bookmarks and choose Annotations to see each saved passage once, with its excerpt and page or page range.
  - A highlight with a note shows up to two lines of it below the excerpt, after a note icon. Tap a row to go to its start. The row's remove button asks before deleting. If the highlight has a note, the question says that the note is deleted too.
  - Bookmarks and Annotations use the interface font for labels and the selected reading font for excerpts, at the same size as Search results.
- In annotation mode, hold a saved passage for its actions. Without a note, the menu shows the appearance pickers and Apply changes, Add note, Adjust, Look up and Delete. With a note, the menu shows up to three lines of the note and Edit note, Color, Adjust, Look up and Delete. Grayscale displays name the second action Style.
  - Look up opens the dictionary for the entire saved passage. It keeps the highlight and note unchanged and discards any unsaved color or style choice. In Quick annotation mode with Immediately save highlight on, hold a word to save it, then hold it again and tap Look up.
- Color opens the pickers in the same menu, with Apply changes and Discard. Discard returns to the note and abandons unsaved appearance changes. Apply changes saves the chosen color and style together and dismisses the menu. Closing the menu abandons unsaved appearance changes. A failed change keeps the previous saved appearance.
- Adjust explicitly enters annotation mode and loads the saved range as an outlined draft with handles. Apply changes saves the adjusted range with the same ID. Close or Discard drops the adjustment and keeps the saved original.
- New highlights and range edits cannot overlap another saved highlight. A rejected save keeps the selection and saved passages unchanged. Legacy overlapping highlights remain readable. Switching away from a failed complete draft offers save and discard actions; tapping outside keeps the draft.

- Add note on a draft saves the highlight with the chosen color and style, then opens the note editor.
  - Add note and Edit note on a saved highlight open the same editor. The editor is a centered card with the patterned backdrop. Its heading reads Add note or Edit note.
  - Below it, the chapter and up to three lines of the passage appear in the reading font with the highlight's marking. A longer passage ends with an ellipsis. The text box shows four lines and opens with the keyboard.
  - On Kobo it uses Nickel's keyboard. If you put the reader to sleep with the keyboard open, Save and Cancel stay above it when you wake the reader. When the keyboard leaves too little room, the card hides the heading, then the passage, then shrinks the text box to two lines. They return when the keyboard closes.
  - Tap Save on the card or on Kobalt’s keyboard to save the note and close the card. Enter and the system keyboard’s Done key do the same. The note includes the word you are typing. Shift+Enter starts a new line.
  - Cancel closes the card without saving. A tap or swipe outside the card, or Escape, does the same if the text has no unsaved changes. Otherwise Kobalt asks “Discard changes to this note?” Discard closes the card. Keep editing, or a tap outside the question, returns to the text with the cursor and keyboard as they were. Cancel after Add note on a draft keeps the saved highlight without a note.
  - Saving an empty note, or one of only spaces and line breaks, removes the note. A note can hold 65,536 UTF-16 code units. A longer note, or a failed save, shows an error below the text box and keeps the text.
  - If the reader closes while the editor or its question is open, for example for USB or with a Home button, Kobalt saves the text and closes the editor. A text over the limit is cut at the limit.
  - Notes are plain text. Adjust keeps the note when it changes the saved range.

## Quick annotation mode

- Settings > Controls > Annotations > Highlighting chooses how highlighting starts.
  - Toggleable annotation mode is the default and works as described above. Quick annotation mode hides the Annotate button and the On and Off indicator, and ignores the two-finger tap, right-click and navigation-bar Annotate shortcuts.
  - In Quick annotation mode, hold a word and drag to extend the selection. Use the same handle controls as in highlight mode to extend it across pages.
  - By default, releasing opens the menu with the color and style choices and Mark text, Add note, Look up and Clear selection. When the selection touches a link, Follow link is added. Five actions use three buttons in the first row and two in the second.
  - The selection keeps its black outline, as in highlight mode. Look up leaves annotation mode and opens the dictionary. A new selection keeps its handles. Holding a saved highlight and choosing Look up uses the saved passage without handles.
  - The other actions and a tap outside the menu end the selection.
  - Annotation mode lasts only as long as one selection, its menu, the note editor or the delete confirmation, so link taps, edge light gestures and other reading input work as usual between selections.
  - Changing the setting while a selection is open ends it.

- Selection handles have a thick bar across the full leading or trailing edge of the text outline and a dot just outside the corner. The dots are up to 36 pixels across at 300 ppi, about 3 mm. Smaller text uses slightly smaller dots with the same touch targets.
  - A held handle grows until the finger lifts, to a maximum of 48 pixels across. A drag starts within 48 pixels of a handle's center, about 8 mm across, also while the selection menu is open.
  - Where the menu card covers part of that area, only the tap target passes presses through, so the card's controls stay usable.

- Ordinary reading taps keep their page and menu actions. A tap on ordinary book text does not open word actions. Link taps follow the Tappable links setting. Long press still opens dictionary or link options deliberately.

## Annotation export

- Sort sits at the left edge of the header, before the tabs. The action cell, just before the close cell at the far right, follows the active tab. Bookmarks shows a bookmark icon and offers Bookmark current page or Remove bookmarked page. Annotations shows an export-arrow icon. Both buttons stay visible when their list is empty.
- The menu opens a centered card with the same patterned backdrop as Library. It covers the full reader, including the status bar, tabs and bottom controls. Tapping outside the card dismisses it without activating the controls underneath.
- On Annotations, the card has Export as Markdown… and Export as HTML… actions.
  - A shared description above the two actions explains ZIP compression and extraction. The card uses the standard action menu with single-line icon rows. A pressed row uses the shared gray background and keeps its normal text and icon colors until release.
  - Export is disabled when the annotation list is empty or unavailable. Choose one format from this card. Each format action has a ZIP-file icon.
- It exports every saved highlight, including its chapter, creation timestamp and any saved note, in a ZIP containing either UTF-8 `annotations.md` or `annotations.html`, according to the selected format.
  - Each document includes the book title and author. Its suggested filename uses a shortened book title, a book identity hash and a `-markdown.zip` or `-html.zip` suffix. The two formats have separate destinations.
- Confirm Export ZIP before exporting.
  - The confirmation identifies the book and selected format. On Kobo, it also shows the destination under `Kobalt/Annotations/` at the root of the drive. PocketBook saves exports in `applications/kobalt/exports/` on the USB drive. If an export exists, the dialog asks Replace annotation export? and requires Replace ZIP. Cancelling preserves the existing file.
  - Kobalt checks again before writing if a file appeared while the first confirmation was open.
- On Mac and Android, confirming Export ZIP opens the system save picker, with its overwrite confirmation enabled.
  - Choose the filename and location there. Cancelling the picker creates no export. A failed write shows an error. Local file exports use atomic replacement; Android document providers control how their files are written. Export does not change annotations or Nickel settings.
- The HTML opens in book order and includes a Sort by list for Book order, Newest first and Oldest first. Date sorts order all annotations together and show each annotation’s chapter. Search filters passages, notes and chapter labels.
  - HTML uses compact `#1`, `#2` annotation links. The numbers stay fixed when the order changes. Exported passages use the saved highlight color and marker or underline style. Libron is embedded for the passages, so the HTML does not need a font download.
- Markdown follows the annotation list’s sort order at export time. Annotations with the same timestamp stay in book order.
- Markdown shows timestamps in the device’s timezone at export time. HTML uses the browser’s locale and timezone. Exports omit page numbers.
- The checked Show annotation styling option below search hides or restores marker fills and underlines.
  - It keeps passages, notes and the embedded font visible, and applies to printing.
