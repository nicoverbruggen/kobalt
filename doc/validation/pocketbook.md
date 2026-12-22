# PocketBook validation

Start a book from Home with Kobalt stopped. Close the task and repeat with a different book. In both Hybrid and Accurate, check that the logo appears with “Starting Kobalt…” at the bottom. The caption should disappear when book loading starts. Check that the logo stays in place until the first page appears, without a blank frame or progress bar. Fast switches from Recent books and fast opens from Kobalt's Library should still skip the loading screen. On these two paths, a slow opening should show progress only after three seconds.

Compare the first launch after installation with another cold launch of the same book. In `pocketbook-startup`, `launcher_ms` estimates the time from the shell launcher to `main` using the firmware uptime clock. A value of `-1` means the timestamp was unavailable. The `wall_ms` and `gui_cpu_ms` values are cumulative from entry to `main`. On multicore devices, font reads can overlap Qt startup. The `qt_screen` to `opening_fonts` interval includes the remaining wait for font data, the profile claim and font installation. The `splash_submitted` to `diagnostics` interval includes log initialization. The `diagnostics` to `verify_assets` interval measures the remaining wait for verification. Compare `splash_submitted` with `verify_assets`, `engine_inputs` and `window`. Follow the PocketBook progress read, `opening-phases` and `reader-shown` for book loading and the first page paint. Use video to measure the wait before the shell starts and the time it takes the panel to display each submitted frame.

With Show Kobalt Library enabled, open an EPUB from Home with Kobalt stopped. Return to the Library and check that the shelf uses the saved theme, shows the book's progress and accepts input. Repeat after switching books from Recent books. With the Library disabled, check that Back still returns to PocketBook Home.

Check for no `assets-rechecked` events and at most one `assets-hashed` event during startup. If verification finishes before diagnostics start, the log can omit both `assets-hashed` and the `assets-set-aside` warning. A missing warning does not prove that all optional fonts passed verification. Check the `verify_assets` timestamp in `pocketbook-startup`. The `fonts` count records the bundled files supplied to the engine. Check that the typeface picker still previews a recommended font and a supplemental font. Open a book with hidden images and check the placeholder text. After USB storage export, check that the next launch verifies the assets again.

Open Type Tester directly from Home in Hybrid mode with no saved position. Check when `reader-fonts-prepared` finishes relative to startup. Tap forward as soon as the cover appears. Compare the time from `page-turn-input` to `page-turn-painted` with a run where you wait one second before tapping. Record the input time relative to `reader-shown`. Check the `chapter-load` events for interrupted or repeated layout of the same chapter. Repeat from a saved position in the middle of a chapter and check the passage.

Open two different books from Home, then return to the first. Compare `reader-controls-prepare` on the first opening and each switch. Check for `reader-window-parked` after closing a book and `reader-prepared-window` on the next opening. Open the menu and check the title, position, bookmarks and Back destination after each switch. Opening the live book again from Home should skip both the close and the new opening.

Use PocketBook Home to check book delivery. Open Kobalt from Applications, turn on Show Kobalt Library and leave the indexed Library running. Switch to PocketBook Home and tap an EPUB cover. Check that the selected book opens directly and Library closes it to the shelf. Switch Show Kobalt Library off and on while reading and check the button changes without a new opening. Repeat with another cover and with Show Kobalt Library off. Check that the Back button in the toolbar keeps the live book. A direct executable launch skips the firmware dispatch and the profile handoff.

With Show Kobalt Library off, choose Back from a book opened by PocketBook. Repeat with physical Home. Kobalt must stay in the task list with the EPUB registered in its reader subtask. Move forward and backward over several cycles. Compare the displayed page with the Home progress bar as soon as Home appears and after the checkpoint completes. The bar must update without another tap. Check for one initial `opening-phases` event and a `pocketbook-resumed` event on each unchanged return. Check the title, bookmark shortcuts and reading time.

On InkPad Color 3 firmware 6.10.2854, tapping a cover can advance `books_settings.opentime` before the reader regains focus. That change alone should keep the book open. Check the next save against the row linked by `files.book_id`. The firmware can assign a new ID when it scans a test book.

Home must skip the finish prompt. Check both Home actions with close sync on and off. Only the enabled setting should start a KOSync exchange on an existing connection.

Change the passage in PBReader, including a backward move. Check the displayed text without a new opening event, then publish another Home checkpoint. Repeat with an invalid passage, a replaced file and a different profile. Each needs a fresh opening. Check that the old session cannot overwrite an external edit.

Repeat from Kobalt Library and check that a retry still offers Library titles in Recent books. Open an indexed title from PocketBook, turn a page and close it to the Library. Check its percentage and reading order. Open a different book and check that cancelling a failed save keeps the first book open. A successful switch must register the new book in the same task.

Press physical Home with a book open. Choose a different book while Kobalt is hidden. Check the frames from Home to the new page. The first Kobalt frame should show the logo without the startup caption or any part of the old page. The old book must close once and the new book must open without another tap. Repeat from the Back button in the toolbar and in dark mode. With a save failure, the retry prompt must be visible in the foreground. Cancel the close and check that the original page is visible and accepts input. Check the finish prompt near the end of a book.

Check the return destination after a switch. Switch from Recent books and check that neither Home nor the Library appears between the two pages. In Kobalt Library, choose More > Home, then reopen Kobalt from Applications. Check that the same task returns to the Library. Repeat with a delayed save and a second launch while saving. The second launch must take priority over a pending return to Home. Finally, close the task from the system task manager and repeat with USB storage export. Both actions must release the profile.

Open two EPUBs from Home in the same profile. After the first page appears, open the drawer and switch to the earlier book. Press and hold the other cover to remove it. Return to Home and check that both books remain. Open the removed book again from Home and check that it returns to the drawer in the other book. If a file disappears after the drawer loads, tapping its cover must keep the current book open.

On a Verse with a microSD card, put one EPUB at the card root and one in a subfolder. Open Kobalt's Library and choose More > Rescan books. Open a card book and save progress. With the card removed, rescan and check that its catalog entry remains. Reinsert the same card and check that the book reopens at the saved position.

On the upright Era Lite, check that the upper key advances, the lower key goes back, and Settings shows those defaults. Swap both actions and check them again in a book. In a multipage Kobalt Library the keys should still page the list. Use physical hardware to measure input-to-visible latency, panel settling and ghosting.

On the first Chapters opening after launch, tap Chapters once and leave the device untouched for five seconds. Verify that the list appears before selecting a chapter. Repeat after closing the list. On Era Lite firmware 6.11.2124, a physical trace showed a completed Qt backing-store flush followed by 5.9 seconds until the next press. The monotonic clock advanced only 97 ms during that interval. Qt delivered the queued screen update after the second tap selected a chapter. Compare UTC and monotonic intervals in the same trace when checking for suspend. With interaction tracing enabled, match the nonzero `chapter-frame-hold` ticket to `chapter-frame-submitted` after the InkView update returns. An earlier frame can contain just the pressed Chapters button. Its submission must leave the hold active. Closing the panel or backgrounding the app cancels its pending ticket. On each opening, compare the `rows-*-us` totals for the first row setup pass. A resize can trigger another pass during the same opening. A virtual framebuffer capture can verify submission and list contents. Use hardware for suspend and visible panel behavior.

For the diagnostic clock comparison, open Chapters, close it, and immediately reopen it in the same book. Group samples by `chapter_ticket`. `cpu0_policy_khz` is the frequency reported by the kernel for CPU0's policy. Compare the cumulative kernel ticks per frequency in `cpu0_time_in_state` between the start of row setup, paint and frame submission. A null value means the counter was unavailable. Each sample records its read cost in `cpu_sample_ms`. A `frame-before-firmware-poll` marker means the input pump delivered a pending display update before servicing InkView. Use physical hardware for clock measurements.

The local menu-idle diagnostic launcher enables `KOBALT_PB_MENU_AB=1` with tap tracing. In one reader session, alternate opening and dismissing the reading menu. Odd openings keep the usual idle policy. Even openings hold standby while the menu is visible in the foreground. Leave each menu untouched for ten seconds, tap the center once, wait three seconds, then press the same page key once. Compare the InkView callback times, Qt delivery, display submission and sleep transitions by trial. The callback times measure arrival at Kobalt. Comparing `sample_boot_ms` and `wall_ms` intervals reveals time in system suspend.

In light mode, check **Settings > Display > Page turn animations** on monochrome and color devices. A fresh profile starts with animations off. Enable them for the sweep check. Turn forward and backward on text pages. The sweep starts at the right edge going forward and the left edge going back, with a 20 ms target between strips. With tap tracing enabled, inspect the rectangles in `strip-submitted`. Neighboring strips must not overlap, and the edges between them must be multiples of 8 pixels. For a single turn, at most one `firmware-loop-us` entry may appear between the strips. The trace records these entries only within 500 ms of the last input. Compare with the physical panel to check whether the firmware combines strips. Turn the option off, reopen the book, and verify that neither direction sweeps. Dark mode and full refreshes skip the sweep.

On a physical PocketBook, select a large EPUB from Home with the normal idle sleep setting enabled. Leave the screen untouched while the book opens. Check that the first page appears and that the device can enter idle sleep afterward. Repeat with a cancelled open and an unreadable book. VirtualInkView can verify the InkView sleep-mode changes, but only hardware can verify idle suspend and wake.

With idle sleep enabled, start a search in a large book and leave the device untouched. Repeat during pagination and a Kobalt Library scan. Check that results appear and indexing finishes without another tap. Check that idle sleep resumes after completion or cancellation and that switching away from Kobalt releases its standby hold.

On the Era Lite PB710, the named Applications tile uses a `U_kobalt` entry in `system/config/desktop/view.json` and the same ID in the Applications group's `apps` list. Its launcher is `/mnt/ext1/applications/kobalt.app`. Its regular and focused icons are `applications/icons/kobalt-pbec-106x110.bmp` and `applications/icons/kobalt-pbec-106x110_f.bmp`.

- The USB website installer backs up the Applications layout and file associations, then puts `kobalt.app` first in the `epub:` and `epub3:` rows in `system/config/extensions.cfg`. It saves each previous default in `applications/kobalt/installation/associations.json`. Turning off Use Kobalt as the default EPUB reader restores those readers and keeps Kobalt in Open with.
- On a fresh manual installation, open PocketBook integration from Applications with both options off. Choose Use Kobalt as the default EPUB reader and select Finish. Check the EPUB and EPUB3 entries when the device defines both. On a PB710 with only an EPUB entry, check that Kobalt becomes the first reader and the existing readers stay in the list. Repeat with the EPUB entry supplied by the firmware instead of a user override.
- Turn on Show Kobalt Library, select Continue and open More > PocketBook integration. Check that both choices are on. Turn off the default reader and verify that Applications still opens the Library. Repeat from System in an open book. Changing only Library visibility or upgrading must leave associations alone.
- Open a Markdown file in Kobalt's Library. Check that closing and reopening restores the position in Kobalt and leaves PocketBook's recent books and startup book unchanged.

An extra Applications tile named `@._kobalt` can appear after copying the launcher from macOS. PocketBook also lists the hidden AppleDouble file `applications/._kobalt.app` as an app. Remove that sidecar if present and keep `applications/kobalt.app`, the real launcher.

## Virtual firmware checks

On emulated InkPad Color 3 firmware 6.10.2854, InkView’s `FileType` used the first matching extension regardless of case. The fourth colon in an `extensions.cfg` entry ends the program list. At byte 127 it worked. At byte 128 InkView used the firmware default. When an EPUB3 entry and a PDF entry shared one line, InkView still read the EPUB3 programs and used the firmware default for PDF. Inserting a newline changed the PDF default. Check each configuration in a fresh process so InkView reloads the file.

On emulated InkPad Color 3 firmware 6.10.2854, Kobalt's Library indexed and opened an EPUB in a subfolder of a test filesystem mounted at `/mnt/ext2`. After unmounting it, Rescan books kept the catalog entry. After remounting with an additional EPUB at the root, the Library showed both books. This check covers the mount and scan behavior. Use a Verse with a physical card to check card detection.

The display adapter reads the InkView task framebuffer format and row stride. It supports 8-bit grayscale and packed 24-bit RGB. On color models, check typing and plain text turns with animations off. These use ordinary partial refreshes. Open a color illustration, return to text, then turn again. Drawing and clearing the illustration use HQ refreshes. The next grayscale turn uses an ordinary refresh. A turn that needs HQ updates in one pass even when animations are enabled. Physical color rendering and refresh latency still need hardware tests.

The same 32-bit test ZIP (SHA-256 `007ceac9a15c3ba121d6e340fa01cede4f5dc3670bdae67626c4211565550725`) opened an EPUB, presented a landscape reader viewport, indexed a newly copied StarDict dictionary and exited cleanly on each firmware below. Each firmware selected Kobalt’s power-off bitmap. The bitmap used 24-bit color on the three Color models and 8-bit grayscale on the other models. The test launched Kobalt directly with landscape locked. An earlier build (`b201890498d3d63beea5b5be783a6a833c72fc5c2b03de95e77de97de2058b4a`) read the model string from InkView on each firmware. With automatic rotation enabled, sending landscape and portrait orientation events changed the reader viewport to the corresponding shape on all nine. A physical tilt is still needed to check the accelerometer and its direction.

| Device | Firmware | InkView model | Kobalt page-button labels |
| --- | --- | --- | --- |
| Verse Lite | `U619_6.11.2022` | `PB619` | Hidden |
| Verse | `U629_6.11.2020` | `PB629` | Left and right |
| Verse Pro | `U634_6.10.3425` | `PocketBook 634` | Left and right |
| Verse Pro Color | `U634k3_6.10.2544` | `PocketBook 634k3` | Left and right |
| Era Lite | `U710_6.11.2124` | `PB710` | Upper and lower |
| Era | `U700_6.10.3209` | `PocketBook 700` | Upper and lower |
| Era Color | `U700k3_6.10.2359` | `PocketBook 700k3` | Upper and lower |
| InkPad 4 | `U743g_6.11.1683` | `PB743G` | Left and right |
| InkPad Color 3 | `U743k3_6.10.2854` | `PocketBook 743k3` | Left and right |

On the earlier build, a long press on “optimism” displayed its sideloaded StarDict definition while the container had networking disabled.

On the same Era Lite, tapping Kobalt in stock Applications showed the launch notice. Enabling the Library opened a list containing one indexed EPUB. The test switched back to the stock Home task and tapped a cover outside Kobalt’s indexed folder. The Library process exited, the firmware recorded the selected EPUB path for the new reader task, and Exit Kobalt returned to Home. Reopening the Applications tile went directly to the indexed Library. Opening its EPUB and tapping Library returned to that list. Use the actual tile for this test. A directly launched process running as root owns a different profile socket from a stock-launched reader.

On virtual Era Lite firmware the page buttons moved between pages 1 and 2 of a 32-book Kobalt Library, between the recommended fonts and Kobalt collection in the typeface menu, and between front matter and the title page in the reader. Each path completed ten alternating button presses. The check read the new content after every press. It did not measure physical refresh time.

On the same firmware, portrait lock kept the viewport upright through both sideways rotation events. With Upper set to Do nothing and Lower to Next page, the reader ignored one key and accepted a forward turn from the other. Locking upside down swapped which firmware key produced the turn. With landscape lock and landscape inversion enabled, the firmware Previous key produced a forward turn. These checks injected key events. Button placement and tilt direction still need a physical device.

For a book opened from PocketBook, the same build showed 96% in Kobalt’s epilogue. Selecting Exit Kobalt and Mark as finished returned to stock Home. The stock Library’s detailed list showed “Completed” beside the selected title. The firmware saved the actual page position separately from that finished status.

On the current ZIP, the Era Lite typeface picker showed Minion Pro from `system/fonts/` and Myriad Pro from `applications/kobalt/profile/fonts/` under Sideloaded Fonts. Marking “Trevelyan” in the prologue and exporting as Markdown created a readable ZIP in `applications/kobalt/exports/` containing the book title, chapter and marked word.

The locally built website installer served its own release metadata and package download. It installed and upgraded the current ZIP through its normal controls in headless Chromium. The folder picker returned a private browser filesystem seeded with the Era Lite’s copied Applications layout and handler files and a firmware filename fixture. The first install registered the tile and made Kobalt the default for EPUB and EPUB3. On virtual Era Lite firmware, a direct launch opened an EPUB 3.0 book named `PocketBook EPUB 3 test.epub3`. Closing the reader saved that exact path in the profile. In a cloned firmware profile with a seeded catalogue entry, tapping its stock Home cover launched Kobalt with `/mnt/ext1/books/Navigation 01.epub3`. Exit Kobalt returned to Home. This exercised dispatch for an indexed book. First-time firmware indexing after USB copy still needs a device check. After the test restored the previous defaults, the upgrade preserved them, the per-book handler file, a book and a profile file.

On Era Lite firmware `U710_6.11.2124`, the current ZIP passed four alternating reading sessions with PBReader. PBReader counted 32 pages. Kobalt counted 72 pages on its first close and 71 on its second. After each switch, the displayed words matched the saved EPUB passage, including a return to the previous chapter. Both readers exited normally. In an earlier run PBReader exited with signal 11 during teardown after displaying and saving the expected passage.

On Era Lite firmware `U710_6.11.2124`, ZIP `5bb90b70e64f0b71cbd39fc0096ab48ff453185314c8b777dfb7c138f5611a08` showed the book cover on the firmware lock screen. Kobalt accepted a page turn after unlock. The stock power-off viewer loaded Kobalt’s cover bitmap, which contained the “Powered off” label. The virtual display capture did not show that final frame. Selecting Stock restored the previous lock bitmap and power-off logo selection. An earlier build also displayed the Card design on the lock screen. A physical shutdown is still needed to check the panel.

### Shutdown and startup

On InkPad Color 3 firmware 6.10.2854, the monitor checks the last active task, ignoring system overlays. Before closing tasks it saves the registered book path in `/mnt/ext1/system/state/current`. Startup consumes the saved path and checks Open at Startup. The temporary file `/tmp/.current` can disappear while a book is open. Its absence alone does not indicate a failed handoff.

Make Kobalt the default EPUB reader. Open a cover through PocketBook and turn to a distinctive passage before each shutdown. Check the path in `/var/run/task/<task>/0/book` and the visible passage. On a stopped emulator, check the saved path before booting the same disk. After boot, check the destination and confirm that the firmware consumed the saved path.

For reboot, turn a page and reboot directly from the reader without visiting Home or putting the device to sleep. Either action saves the page and can mask a missed shutdown. InkView can request exit through the event loop result before it sends `EVT_EXIT`. Check that Kobalt finishes saving even in that case.

| Open at Startup | Action | Saved path | Expected destination |
| --- | --- | --- | --- |
| Last opened book | Power off while reading | EPUB | Kobalt at the same passage |
| Last opened book | Press Home, leave the reader running and power off | None | PocketBook Home |
| Main menu | Power off while reading | EPUB | PocketBook Home |
| Last opened book | Reboot while reading | EPUB | Kobalt at the same passage |

### Task switching

PocketBook build 1512 from `c4844925` (ZIP SHA-256 `205f7bb81d4b985f3f608f3dc02a08887e58cf85f3fa783e9d236087e4a82171`) opened two EPUBs on each firmware in the table. The second launch returned successfully, the first process stayed alive, and the firmware current-book marker changed to the second EPUB. Each run preserved a replacement stock lock bitmap, removed Kobalt’s previous power-off bitmap and closed normally. These checks launched the packaged executable directly.

On virtual Era Lite firmware, a temporary database write failure kept the first book open. The firmware displayed Retry after the second process exited. Once storage accepted writes again, tapping Retry in the existing task opened the requested EPUB. Repeat the test from the stock Home tile on hardware to check focus and physical refresh.

Native checks verify that saved Kobalt artwork and per-book privacy settings do not override the firmware screens on PocketBook. Upgrade checks restore a bitmap installed by an older build and preserve a bitmap changed in PocketBook Settings.

## Era Lite hardware checks

- Install through the website over USB. Open Applications after disconnecting. Check the tile name and both the idle and selected icons.
- Launch an EPUB from Home with another Kobalt book open and a failed save pending. Verify that Retry is visible in the existing task, restore writable storage and tap Retry. Check that the selected EPUB opens and exits to Home.
- Open two different EPUBs from PocketBook, including one while Kobalt’s Library is open. Check the title and the destination after closing each book. Turn off EPUB handling in Settings and try both the previous default and Kobalt from Open with.
- Compare the same EPUB, chapter, font settings and Library folder on the fork and the candidate. Start each run after indexing and pagination finish. Film the button and panel together. For page turns, menu opening and Library paging, measure from the press to the first changed pixels and to the settled frame. Alternate builds and compare the median and slowest of ten repetitions per action. Record the steps for any stall.
- Check upper and lower page buttons upright, upside down and in landscape. Repeat with custom actions and orientation lock. Check the stock Home and power keys.
- In Portrait with the Layout padlock open, sleep and wake on a known passage with the buttons on the left. Turn the device until the buttons are on the right, then turn it back. Check that the text stays readable and taps reach the correct controls. Repeat with the buttons on the right and after changing grip during sleep. With the padlock closed, check that the page keeps the locked direction. In a tap trace, `panel-orientation-reset` records the InkView orientation that Kobalt cleared. A `detail` of 3 means InkView applied a half turn.
- Check that the stock lock and power-off artwork survive an upgrade, page turns and closing the book. After power-on, check PocketBook’s selected startup destination.
- With both frontlight schedules active, adjust brightness and then warmth in separate runs. Check which schedule stayed on.
- With Wi-Fi off, start a manual sync or dictionary download and check the firmware prompt. Try automatic sync with an unavailable network while turning pages. Repeat with Wi-Fi already on and check that it stays on.
- Read forward in one reader and back a chapter in the other, using different font sizes. Compare the first visible passage after each handoff. Mark the book finished in Kobalt and check the status in PocketBook Home.
