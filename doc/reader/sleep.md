# Sleep, USB and power

On PocketBook, the firmware controls the lock screen and the power-off logo. Use PocketBook Settings to choose artwork. Kobalt does not offer a sleep design or per-book sleep-screen privacy on this platform.

Saving a highlight immediately before sleep finishes the accepted save before hardware suspend. The engine pauses after the save's text queries finish, and a write that completes after the initial sleep checkpoint requests another checkpoint before suspend. Sleep alone does not save an unconfirmed selection.

- Search in a book closes when the device sleeps. After wake the page shows. Show previous search results brings submitted results back, but text that was typed and not submitted is lost.

- If sleep interrupts a book opening and the final checkpoint fails three times, Kobalt keeps the unsaved position in memory.
  - The device can suspend once active writes finish. After wake and PIN unlock, Kobalt tries the checkpoint again. If that attempt fails, Retry saves the retained position after storage recovers. Quit discards it.
  - Power-off and reboot try the checkpoint again within their ten-second limit. Low-battery power-off leaves it unsaved.

- Kobalt pauses reading time when Nickel signals sleep.
  - If Nickel shows its sleep view first, Kobalt uses the visible view to start the same transition. A native power view also queues a check, which covers add-ons that replace Kobalt's sleep-view hook.
  - Kobalt leaves the PIN prompt in Nickel's control. `sleep-start` records whether the signal, hook or queued check started sleep. `sleep-view-handoff` records when Kobalt hands off its reader, and `sleep-view-unavailable` records a check that could not hand off.
  - These events describe the application transition. They do not prove that the hardware entered suspend.

- Kobalt checks the power-off callback chain before opening its reader with Nickel Screensaver.
  - Versions 1.0 through 1.2.1 hook only sleep functions. Kobalt leaves those hooks in place and checks that its power-off callback still reaches Nickel.
  - Versions 1.3.0 and 1.3.1 also hook power-off. If Screensaver has replaced Kobalt's hook, Kobalt reconnects its save gate through Screensaver's call-through pointer. Both load orders retain Screensaver's image preparation and block new Kobalt saves before Nickel powers off. This also applies to battery-low software shutdown.
  - Other NickelHook mods can forward power-off calls between Kobalt, Screensaver and Nickel. Kobalt checks their declared callbacks without changing them. If a callback loops or Kobalt cannot verify the path to Nickel, the reader stays unavailable for that startup attempt and records `screensaver-power-hook` with `ready=false`.

- Select **Stock** when Nickel Screensaver should supply the image.
  - The Kobalt options display their own image above Nickel's sleep view. Nickel Screensaver 1.3.1 recognizes only Nickel's built-in reader for its reading-page overlay. Kobalt can use the same PNG files directly in its own overlay mode.
  - Nickel Screensaver still handles its own wallpaper settings when Nickel controls the sleep screen.

- Before sleep, Kobalt saves its position and pauses its work.
  - The page stays on screen until Nickel's sleep screen is ready.
  - When Kobalt shows its own sleep screen, it requests a full flashing refresh with the first cover frame if the outgoing page had a large illustration, visible color on a color panel, or an open image.
  - A plain text page in Kobalt needs no extra flash. When returning from Nickel Home, My Books, the browser or a native dialog to a Kobalt sleep cover, Kobalt always requests a full flash.
  - If Kobalt cannot identify the outgoing screen, it requests the full refresh. Battery and clock updates do not request this cleanup again.
  - On MediaTek Kobos, including Libra Colour and Clara Colour, and on i.MX6SLL Kobos, Kobalt requests ordered hardware dithering for sleep and power-off previews and full sleep images. Other i.MX models, Sage and the original Elipsa use Kobo's software dithering on firmware 4. The request keeps the existing refresh area and flash policy. The Nia on firmware 6 keeps its normal rendering.
  - On Kobo, a change in charging percentage repaints the area around the changed digits and battery icon, even when Nickel displays the sleep image rotated.
  - While Kobo's awake PIN screen is visible, Kobalt lets Kobo receive orientation sensor readings so the PIN screen can rotate.
  - Kobalt keeps the saved reading orientation and stays hidden. Returning to sleep blocks those readings again. After wake, Kobalt waits for Nickel's sleep or PIN view to close and for USB storage to finish remounting.
  - It then checks authorization and restores page-turn input before it shows the book again. The frontlight can finish fading in while the page is already visible.
  - If wake or USB cancellation arrives while the previous operation is still releasing resources, Kobalt completes that release before checking authorization again.

- Settings > System > Hide this book while asleep saves a privacy choice for the open book.
  - When Settings closes, a request to hide the book takes effect on sleep and power-off screens while the save is pending. A request to show the book takes effect only after the save succeeds.
  - It keeps the selected Kobalt design, progress and status while hiding the cover and identifying text. Reading page uses a blank background, and PNG over text keeps its artwork over that blank background. Kobo’s screen uses a safe Kobalt status card.
  - No cover, title, author, chapter or reading-page text is used. Cover-based designs retain their status elements over black. Cover shows a question mark in place of its hidden cover. Widgets omits the book tile. Framed leaves the artwork area empty.
  - Night and Letter use anonymous progress text. Other books retain their own choices. The choice survives reopening and Mark as unread. When Kobo's last-read book has this choice, Kobalt also covers the native sleep and power-off screen after the reader closes.
  - If the last book or its choice cannot be read, Kobalt uses the neutral screen until it can verify the choice. This requires Kobalt to remain installed and enabled; older builds and another reader do not apply the choice.

- On Kobo and Tolino, Settings > System > Sleep screen while reading opens the Lock screen gallery. It shows four previews per page with the current book and reading progress. Tap a preview to save it and close the gallery.
- The first page offers **Stock** on Kobo and Tolino, followed by Custom, Reading page and Bookmark. On Kindle, Custom comes first.
  - The setting also applies outside the reader, such as on Home and in My Books, when Kobalt opened Nickel's last-read book. Nickel chooses the book from its in-memory library. If it chooses an unread or finished book, Kobalt still honors that book’s privacy setting. A public unread or finished book uses Nickel’s screen.
  - Outside the reader, Kobalt keeps the current portrait direction, including upside down. From landscape, it uses upright portrait. If the device powers off while asleep, the power-off screen keeps the same direction.
  - Kobalt then draws the screen at sleep or power-off from current data: the book's saved position for its status, Nickel's progress, title, author and full-size cover, and the wallpaper folder.
  - Nickel's progress matches My Books, also after reading the book in Nickel's own reader. While Nickel's own reader shows a book, Nickel keeps its own sleep screen.
- Reading page and PNG over text dim Nickel's current screen, such as Home, and draw the status over it. PNG over text adds a PNG from the same folders as in the reader. If Kobalt cannot capture that screen, it uses the cover. Without a cover or wallpaper, the status stays on blank paper.
- Selecting **Stock** for a public book or selecting a book Kobalt never opened leaves Nickel's screen. Until Kobalt can verify the selected book’s privacy setting, it shows the neutral screen. Outside the reader, the text and remaining time that need an open book are left out.
- Kobalt keeps the reader backdrop in memory for the current sleep. Closing a book or connecting USB does not save a backdrop for later use.

- In Custom, set Status to Random status to choose a new indicator each time the device sleeps.
  - Kobalt picks from Bookmark, Card, Seal, Stamp, Pill and Caption. It keeps the selected background. For example, use the book cover every time, or choose Random wallpaper to vary both. Battery updates keep the same indicator.
  - Power-off uses its configured background and status. If both statuses are random, they share the same pick for that sleep.

- Bookmark is the default. While charging or fully charged, it shows the battery percentage and icon above the status label. The status label, reading progress and remaining time stay in place as the battery row appears or disappears.
- Bookmark, Card and Cover use Kobo's full-screen cached cover if available, then the cover embedded in the book. On Tolino, these designs try the embedded cover first because the cached image can show the title page. The image fits without cropping and empty space is black. If no cover is usable, Kobalt uses the reading page.
- Reading page dims the current page. An unavailable or changing page uses Kobo's sleep screen. Menus and dialogs are omitted. If you [tap to hide the header and footer](navigation.md), their text stays hidden. Visible clocks show a lock icon.
- **Stock** uses the device’s built-in sleep image.

- Seal, Stamp, Pill and Caption add status information to the full-screen cover. Pill omits the reading percentage when it is unavailable.
- Widgets places a smaller cover above reading progress, today's reading time and the remaining time.
  - Today counts active reading since local midnight, across books and sleep, without resetting the reading-session timer. The next sleep capture uses the current date even when the book has stayed open for several days.
  - A screen already displayed while asleep is not repainted at midnight.
- Framed shows the cover on paper with the status, progress and remaining time below it, so no text covers the art. Night, Ring, Lines and Letter use typography instead of the cover. Letter uses the chosen reading font, with Libron as its fallback.
- Kobalt sleep screens follow the reading orientation by default, including both landscape directions and inverted portrait. Turn off Follow reading orientation with the rotation button beside Close in the sleep-screen gallery to keep portrait sleep screens. Inverted portrait reading still keeps its direction; landscape reading uses upright portrait. This can give portrait covers more space.
- Wake restores the reading orientation. With Follow reading orientation off, page and PNG backdrops captured in landscape fit inside the portrait screen without cropping or changing the reading page. Kobo controls the orientation of its Stock screen.
- Caption and Widgets use Libron for the whole title when it contains letters that Instrument Serif lacks and Libron covers them. This keeps Vietnamese tone marks in the same typeface as the rest of the title.
- Long book titles, chapter titles and author names stay within their text areas. Text that does not fit ends with an ellipsis. Letter reserves room for its charging message, wake instruction and signature. Line breaks in metadata become spaces. These display limits do not change the book metadata.
- Battery changes redraw only each design's status area.

- Custom combines one background with one status.
  - The backgrounds are Book cover, Reading page, PNG over page, Wallpaper and Blank. The statuses are None, Random status, Bookmark, Card, Seal, Stamp, Pill and Caption. Tap Custom in the gallery to open its editor.
  - The editor shows a large preview. The Background and Status rows center the choice and its position between the arrows, as in Reading page (2 of 5). Long wallpaper names end with an ellipsis so the position stays visible.
  - Done saves Custom and returns to the gallery with Custom chosen. The first time the editor opens, it starts from the chosen design when that design is a background with one status.
  - Same screen for sleep and power off is on by default. Turn it off to edit a separate power-off screen with the Sleeping and Powered off buttons. Charging uses the sleeping screen.
  - A Custom screen with a hidden book keeps its status over the neutral background and leaves out its wallpaper and PNG.

- On Kobo and Tolino, put PNG and JPEG wallpapers in `.adds/kobalt/wallpapers` on the device. Kindle has no wallpaper folder or wallpaper help button.
  - The question button in the editor's header explains this.
  - Kobalt adds `.adds/kobalt` to Nickel's `ExcludeSyncFolders` setting when it starts, so these images and the PNGs for PNG over text stay out of My Books. It keeps any exclusion that is already set, and does nothing when that already covers `.adds/kobalt`.
  - Uninstalling Kobalt leaves this exclusion in place. Kobalt's covers and images stay on the drive, and Nickel would otherwise list each one as a book. The Background row has one stop for each file and a Random wallpaper stop before them. Random picks a file at random again after each wake, which can be the same one.
  - Kobalt decodes wallpapers off the reading thread when a book opens, and again after wake only for Random. They are scaled to cover the screen within the image limit. The Custom editor decodes a wallpaper at the size of its preview.
  - A wallpaper fills the screen and is cropped at its longer side. Without a usable wallpaper, the reading page stands in, as for a book without a cover.

- A status can move.
  - Seal, Stamp and Card go in any corner. Bookmark hangs on the left or the right. Pill and Caption sit at the top or the bottom. In the Custom editor, tap a dashed area on the preview to move the status there.
  - Hold Bookmark, Card, Seal, Stamp, Pill, Caption, Reading page or PNG over text in the gallery to open its position page, which works the same way. Reading page and PNG over text move their bookmark or card.
  - A position belongs to the status, so the Seal design and a Custom screen with the seal share it. Only for this book on the position page keeps a separate position for the open book.
  - A book's own position survives Mark as unread, like its privacy choice. Battery changes still redraw only the moved status.

- Long-press Night in the gallery to change its sleeping greeting. The greeting accepts up to 40 characters. Save an empty field to restore Goodnight. Charging and power-off keep their state labels.

- The bookmark overlay uses a light background with dark text and outline in light mode. Dark mode keeps a dark background with white text and outline. Power-off keeps the dark appearance.

- PNG over text dims the reading page and draws a transparent PNG over it.
  - Put your PNGs directly in `.adds/kobalt/screensaver` or `.adds/screensaver` on the Kobo drive. Kobalt chooses from both folders and can use either one on its own. It does not require Nickel Screensaver or use its wallpaper subfolders.
  - If neither folder has a usable PNG, tapping its preview explains where to add one. An existing PNG selection falls back to the dimmed reading page until an image is available.

- Settings > System > Power Savings offers Smart Wi-Fi power saving on supported Kobo firmware 4 devices. It defaults to on.
  - The saver checks Wi-Fi after the final sleep sync. It can also skip Nickel's automatic reconnect on wake. See [Power mechanisms](../power-mechanisms.md) for the rules.
  - Opening a book leaves Wi-Fi on. Nickel can block a page turn while it shuts Wi-Fi down.
  - The saver leaves Wi-Fi alone for books that Nickel syncs, while Bluetooth is on or its state is unknown, while a connection or sync is active, and after the user turns Wi-Fi on in the current book.
  - Nickel turns Wi-Fi off by itself after about two minutes without network traffic. Firmware 4.x also waits until 15 minutes after its last Bluetooth activity signal.
  - Nickel sends one when it starts and when its own reader opens a book, even with Bluetooth off. Opening a book in Kobalt sends none. On [supported firmware 4 builds](../validation/kobo.md#pewter-the-fake-nickel), Kobalt can ask Nickel to retry its idle check while reading when Bluetooth is off. This works independently of the power saver.
  - Desktop previews do not show the setting.

- The gallery replaces the separate Sleep indicator setting.
  - Reading page and PNG over text retain their previously saved Bookmark, Card or None indicator. Bookmark and Card show the status, percentage read and estimated time left when available. Without any of them, the bookmark is shorter and holds only the status, or the battery and the status while charging, centred above its notch. A finished book shows 100%.
  - Both styles show battery level only while charging or charged, and update when Nickel reports a change. None shows only the page and any selected PNG. With a PNG, Bookmark and Card appear above the artwork.
  - During foreground shutdown the selected design shows Powered off. Restart uses Kobo's restart screen.

- Nickel's standard confirmations, progress dialogs and native dialog containers appear above the open Kobalt page, including Wi-Fi permission, connection and USB prompts.
  - On firmware 4 and 6, Kobalt's reader and Library are pages of Nickel's view stack, as Nickel's own reader is. The dialogs then lie over the page as Nickel places them, with their own styling, buttons and callbacks. See [Nickel views and display](../nickel-views.md).
  - Where the firmware lacks the functions for that, Kobalt's reader is its own window. The dialogs then keep Nickel’s widget parent and styling, with a temporary window above Kobalt. One copy of the covered reader area supplies the background until the dialog closes. Closing a dialog, sleeping or closing the reader restores the native window flags.
  - Reader shortcuts are paused until the dialogs close. Cancel on the USB confirmation keeps the book open.
  - Nickel's browser lies over the page, or covers it, as Nickel's own views do. A reader that is its own window hides while the browser shows and returns when it closes.

- A confirmed USB connection first saves the open book: the position, reading time, Nickel's progress and queued bookmarks and highlights.
  - For a local document, the Library saves only Kobalt’s records. Shared books use the same save as in My Books. USB can replace an open Retry prompt with a new save. If power-off starts during the USB save, it waits for the same save.
  - Kobalt gives this save at most three seconds. Kobalt tries to save the reading position even if all bookmark or highlight retries fail. A save that fails gets the usual attempts and no Retry dialog. When the save ends or the time is up, Kobalt drops the saves that have not started.
  - A write or annotation export already using storage must finish and its files must close before Nickel can export storage. If the three seconds pass, recent changes can be lost.
  - A book that is still opening releases without the final save. For books opened through Nickel, Kobalt also skips the final save if it is already releasing the book or if Nickel starts USB without asking. Reopen the book from the library afterwards.

- Power-off, low-battery power-off and reboot first save the open book, as USB does.
  - While the reader is visible, a Shutting down or Restarting notice covers the page during the save. Kobalt gives the save at most ten seconds. A failed save gets the usual attempts and no Retry dialog.
  - When the save ends, Kobalt closes its profile and Nickel continues. When the ten seconds pass, Kobalt blocks new profile and native writes without waiting for a running write, and Nickel continues. Recent changes can then be lost.
  - Kobalt draws the configured power-off screen before the save, including when the device powers off from sleep.
  - When the application exits, Kobalt stops its engine worker before releasing any remaining cached engine documents.

- The Use Kobo screen preview follows Kobo’s current cover visibility, full-screen cover and information-panel settings. It represents the native layout with the open book’s cover and progress. Kobo draws the actual sleep and power-off screens.
