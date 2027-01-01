# Android reader

Reading time pauses when Android puts the app to sleep or it becomes inactive. It resumes when the app is active and the reading page is visible. A book that finishes opening in the background does not start counting time until the app becomes active. If Android pauses the app while a close error is on screen, Kobalt tries to save the reading position. The error stays on screen so you can retry the failed save.

- Debug builds appear as Kobalt on the home screen. They use a separate app ID from releases and add `-debug` to the displayed version. Both apps can be installed together. Each keeps its own books, settings and reading progress.

- Android opens unprotected EPUB, [FictionBook and plain text](library.md#fictionbook-and-plain-text), and [Markdown](library.md#markdown) books. The app starts in the [library](library.md#library). On first use, Open a single book opens the document picker; Choose folder opens the system folder picker and scans for books.
- Books opened individually or through another app's Open with menu join the library and open immediately. Kobalt copies imports to private storage. The import limit is 1 GiB for all supported formats. This limit does not apply to books opened from a selected folder. Markdown and plain text must fit in available memory. Large FictionBooks can open chapter by chapter. Choose a file ending in `.fb2.zip` for compressed FictionBook. Reading position, bookmarks and settings stay on the device.
- While opening, Kobalt shows the same loading layout, logo, progress bar and delayed hint as Kobo. System Back cancels opening, including a folder book that Android is still copying, or returns from the reader to the Library. At the root Library, system Back leaves the app.
- By default, Volume Down and Page Down advance on the initial key press; Volume Up and Page Up go back.
  - Settings > Controls > Hardware buttons maps each available volume button to Previous page, Next page or Do nothing while reading. Page Up and Page Down keep their directions. Devices without volume keys hide Hardware buttons.
  - These keys follow the reading order in both left-to-right and right-to-left books; touch swipes follow the page direction. Holding or releasing a key does not request another turn. Device button remapping can affect when Android delivers these events.
- Protected or invalid EPUBs show an error over the library; Android has no built-in Kobo reader to hand them to. See [Android limitations and setup](../building.md#android).

- The Android launcher icon is an outlined open book with Kobalt's serif K and a bookmark. The artwork fills more of the icon while leaving space for the launcher’s adaptive mask.

- On compatible BOOX devices, the Library offers Kobalt's recommended refresh settings once if the current EinkWise profile differs. Kobalt checks both the app profile and any separate refresh settings for its Android activity. If an earlier version missed a conflicting activity setting, the Library can offer to repair it once. **Not now** keeps your settings and dismisses the offer for this installation. To apply the settings later, choose **Settings > System > Developer > Apply Kobalt refresh settings** from the Library or an open book, then **Apply**. Kobalt saves your place before changing its own EinkWise profile. Reopen Kobalt after it closes. This replaces the refresh settings for Kobalt only. Choosing **Cancel** leaves them unchanged.

- The reader clock follows the 12-hour or 24-hour format selected in Android settings.
- Android follows the device’s rotation setting on the start screen, in the library and on the reading page. Its Layout menu omits Kobo’s manual rotation controls.
- Android shows system bars on the start screen and in the library, and hides them while reading.
- In Settings > Display > Keep screen awake, choose 2 minutes (the default), 5 minutes, 15 minutes or 30 minutes. Use system timeout leaves the screen entirely under Android's control.
  - The interval starts when the reading page appears. Touches, scrolling and key presses, including the volume and page buttons, restart it. Redrawing the page does not.
  - Kobalt releases the screen when the interval ends, the reading menu or Settings opens, the book closes or the app loses focus. Android decides when to turn off the screen. You can still lock the device at any time.
  - The Library, the surrounding app surface and system-bar icons use the saved light or dark theme, including after returning from a book.
  - The book-opening screen stays visible until the system bars finish hiding and the first page is ready at the final reading size, with its discovered images loaded.
  - If a system bar is still visible 1.5 seconds after the first page is ready, the page shows with the current geometry, so a device that cannot hide a bar still opens the book.
- On Android, the Library stays inside the system safe area, below the status bar and above the navigation bar.
  - While a book is open, the system bars are hidden. The page paper fills the camera band and the text stays clear of it. On Android 11 and later, the two-row reading menu on a portrait phone can place Library and the battery beside the camera when both fit. A camera near an edge moves the adjacent control inward. A wide notch leaves just the back arrow with its divider and the battery icon. If there is too little space for these controls and the page-count indicator, both rows stay below the cutout. Footer text keeps clear of the rounded screen corners that Android 12 and later report.
- A cutout at the side stays outside the Library and reader as equal margins on both sides. Their content stays centred. The bands follow rotation and inset changes.
- The Android keyboard does not change the layout of an open book. The page behind it keeps its text, and note and preset dialogs move above the keyboard.
- On a bookmarked reading page, the ribbon continues through the top camera band to the screen edge. The text and controls keep their safe-area positions.

## Resource Folders

- In Library, open More > Resource Folders.
  - Choose a separate folder for Dictionaries, Fonts and Custom icons with Android's system folder picker. These folders can be on internal storage or an SD card. For example, create `kobalt/dictionaries`, `kobalt/fonts` and `kobalt/custom-pins` on the card, then select each folder.
  - The folder names are suggestions; Kobalt uses the folders you choose. Android can prevent selecting a storage root or a protected folder, so select the subfolder itself.

- Tap a row to change its folder. The X beside a selected folder clears that choice without deleting the source files. Cancelling the system picker keeps the previous choice. Folder access survives app and device restarts unless the provider or Android revokes it. No broad storage permission is requested.

- Close and reopen a book to load changes.
  - Kobalt refreshes the selected folders on the opening worker and keeps private working copies because fonts and dictionaries need seekable files. It compares names, sizes and modification dates to reuse unchanged copies. Providers without reliable dates are read again.
  - Removed files leave the working copy after a successful refresh. A folder that cannot be read keeps its last successful copy and reports the error. Clearing a choice removes that working copy at the next opening. Original files are never changed.

- The font and dictionary imports skip macOS metadata files whose names start with `._`. Fonts use `.ttf` or `.otf` files, directly in the selected folder or up to two folder levels below it. Custom icons use the [SVG format and limits](annotations.md#bookmarks) and must be directly in their selected folder.

- Extract [custom StarDict dictionaries](dictionaries.md#custom-stardict-dictionaries) in the selected folder or up to two levels below it. They appear in the lookup selector alongside downloaded dictionaries. Removing a download leaves the selected folder intact.

- Discovery checks at most 256 entries for icons and 2,048 entries for fonts or dictionaries.
  - Each font is limited to 100 MiB and each dictionary file to 512 MiB. A working copy is limited to 1 GiB. If a folder exceeds these limits or copying fails, Kobalt retains its previous successful copy.
  - Oversized SVG files are retained as rejected names for the custom-icon warning. The first refresh needs enough free app storage for the selected files; a changed snapshot temporarily needs space for both copies.

## Screen brightness and warmth

- On ordinary Android devices, swipe up or down along the left edge while reading to adjust screen brightness.
  - The Light panel also has a brightness slider. Manual changes turn off Follow system brightness and save the level for later reading sessions. Follow system brightness restores Android’s brightness policy, including its adaptive brightness setting. This choice is remembered too.
  - The Library follows system brightness. Kobalt does not change the device’s global brightness setting or request permission to modify system settings. Compatible BOOX devices retain their native frontlight controls.

- A cancelled brightness gesture restores the level and system policy from before the gesture. The percentage shown while following the system comes from Android’s configured brightness setting; adaptive brightness can change the actual screen output. Settings on Android omits Open books automatically, which selects Kobalt or Nickel on Kobo.

- When the reader uses a hardware-accelerated Android texture layer, the Light panel also has a Warmth slider. The slider and right-edge swipe adjust warmth in 1% increments. Kobalt saves completed adjustments for the next reading session and restores the previous level when a gesture is cancelled.
  - Warmth at 0% uses the original colours. Higher levels tint the page, images and reader controls. The tint applies only while reading. Android's Night Light and the reader's brightness setting are independent. Warm colours can appear dimmer at the same brightness setting.
  - BOOX devices use their native frontlight controls when available. Android does not reliably identify the physical panel technology, so the software control checks the render layer rather than the panel type.
