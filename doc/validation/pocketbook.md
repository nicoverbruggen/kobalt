# PocketBook validation

Use stock Home in VirtualInkView to check book delivery. Open Kobalt from Applications, enable Standalone Mode, and leave the indexed Library running. Switch to PocketBook Home and tap an EPUB cover. Check that the selected book opens, the previous task exits, and closing the book returns to PocketBook. Repeat with another cover and with Standalone Mode off. A direct executable launch skips the firmware dispatch and the profile handoff.

On a Verse with a microSD card, put one EPUB at the card root and one in a subfolder. Open Standalone Mode and choose More > Rescan books. Open a card book and save progress. With the card removed, rescan and check that its catalog entry remains. Reinsert the same card and check that the book reopens at the saved position.

On the upright Era Lite, check that the upper key advances, the lower key goes back, and Settings shows those defaults. Swap both actions and check them again in a book. In a multipage Kobalt Library the keys should still page the list. Use physical hardware to measure input-to-visible latency, panel settling and ghosting.

On the first Chapters opening after launch, tap Chapters once and leave the device untouched for five seconds. Verify that the list appears before selecting a chapter. Repeat after closing the list. On Era Lite firmware 6.11.2124, a physical trace showed a completed Qt backing-store flush followed by 5.9 seconds until the next press. The monotonic clock advanced only 97 ms during that interval. Qt delivered the queued screen update after the second tap selected a chapter. Compare UTC and monotonic intervals in the same trace when checking for suspend. With interaction tracing enabled, match the nonzero `chapter-frame-hold` ticket to `chapter-frame-submitted` after the InkView update returns. An earlier frame can contain just the pressed Chapters button. Its submission must leave the hold active. Closing the panel or backgrounding the app cancels its pending ticket. On each opening, compare the `rows-*-us` totals for the first row setup pass. A resize can trigger another pass during the same opening. A virtual framebuffer capture can verify submission and list contents. Use hardware for suspend and visible panel behavior.

For the diagnostic clock comparison, open Chapters, close it, and immediately reopen it in the same book. Group samples by `chapter_ticket`. `cpu0_policy_khz` is the frequency reported by the kernel for CPU0's policy. Compare the cumulative kernel ticks per frequency in `cpu0_time_in_state` between the start of row setup, paint and frame submission. A null value means the counter was unavailable. Each sample records its read cost in `cpu_sample_ms`. A `frame-before-firmware-poll` marker means the input pump delivered a pending display update before servicing InkView. Use physical hardware for clock measurements.

The local menu-idle diagnostic launcher enables `KOBALT_PB_MENU_AB=1` with tap tracing. In one reader session, alternate opening and dismissing the reading menu. Odd openings keep the usual idle policy. Even openings hold standby while the menu is visible in the foreground. Leave each menu untouched for ten seconds, tap the center once, wait three seconds, then press the same page key once. Compare the InkView callback times, Qt delivery, display submission and sleep transitions by trial. The callback times measure arrival at Kobalt. Comparing `sample_boot_ms` and `wall_ms` intervals reveals time in system suspend.

In light mode, check **Settings > Display > Page turn animations** on monochrome and color devices. A fresh profile starts with animations off. Enable them for the sweep check. Turn forward and backward on text pages. The sweep starts at the right edge going forward and the left edge going back, with a 30 ms target between strips. With tap tracing enabled, inspect the rectangles in `strip-submitted`. Compare with the physical panel to check whether the firmware combines strips. Turn the option off, reopen the book, and verify that neither direction sweeps. Dark mode and full refreshes skip the sweep.

On a physical PocketBook, select a large EPUB from Home with the normal idle sleep setting enabled. Leave the screen untouched while the book opens. Check that the first page appears and that the device can enter idle sleep afterward. Repeat with a cancelled open and an unreadable book. VirtualInkView can verify the InkView sleep-mode changes, but only hardware can verify idle suspend and wake.

With idle sleep enabled, start a search in a large book and leave the device untouched. Repeat during pagination and a standalone Library scan. Check that results appear and indexing finishes without another tap. Check that idle sleep resumes after completion or cancellation and that switching away from Kobalt releases its standby hold.

On the Era Lite PB710, the named Applications tile uses a `U_kobalt` entry in `system/config/desktop/view.json` and the same ID in the Applications group's `apps` list. Its launcher is `/mnt/ext1/applications/kobalt.app`. Its regular and focused icons are `applications/icons/kobalt-pbec-106x110.bmp` and `applications/icons/kobalt-pbec-106x110_f.bmp`. The USB website installer backs up the Applications layout and file associations, then puts `kobalt.app` first in the `epub:` and `epub3:` rows in `system/config/extensions.cfg`. It saves each previous default in `applications/kobalt/installation/associations.json`. Turning off **Use Kobalt as the default EPUB reader** restores those readers and keeps Kobalt in **Open with**. An upgrade leaves the associations alone.

An extra Applications tile named `@._kobalt` can appear after copying the launcher from macOS. PocketBook also lists the hidden AppleDouble file `applications/._kobalt.app` as an app. Remove that sidecar if present and keep `applications/kobalt.app`, the real launcher.

## Virtual firmware checks

On emulated InkPad Color 3 firmware 6.10.2854, Standalone Mode indexed and opened an EPUB in a subfolder of a test filesystem mounted at `/mnt/ext2`. After unmounting it, Rescan books kept the catalog entry. After remounting with an additional EPUB at the root, the Library showed both books. This check covers the mount and scan behavior. Use a Verse with a physical card to check card detection.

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

On the same Era Lite, tapping Kobalt in stock Applications showed the launch notice. Turning on Standalone Mode opened a Library containing one indexed EPUB. The test switched back to the stock Home task and tapped a cover outside Kobalt’s indexed folder. The Library process exited, the firmware recorded the selected EPUB path for the new reader task, and Exit Kobalt returned to Home. Reopening the Applications tile went directly to the indexed Library. Opening its EPUB and tapping Library returned to that list. Use the actual tile for this test. A directly launched process running as root owns a different profile socket from a stock-launched reader.

On virtual Era Lite firmware the page buttons moved between pages 1 and 2 of a 32-book Kobalt Library, between the recommended fonts and Kobalt collection in the typeface menu, and between front matter and the title page in the reader. Each path completed ten alternating button presses. The check read the new content after every press. It did not measure physical refresh time.

On the same firmware, portrait lock kept the viewport upright through both sideways rotation events. With Upper set to Do nothing and Lower to Next page, the reader ignored one key and accepted a forward turn from the other. Locking upside down swapped which firmware key produced the turn. With landscape lock and landscape inversion enabled, the firmware Previous key produced a forward turn. These checks injected key events. Button placement and tilt direction still need a physical device.

For a book opened from PocketBook, the same build showed 96% in Kobalt’s epilogue. Selecting Exit Kobalt and Mark as finished returned to stock Home. The stock Library’s detailed list showed “Completed” beside the selected title. The firmware saved the actual page position separately from that finished status.

On the current ZIP, the Era Lite typeface picker showed Minion Pro from `system/fonts/` and Myriad Pro from `applications/kobalt/profile/fonts/` under Sideloaded Fonts. Marking “Trevelyan” in the prologue and exporting as Markdown created a readable ZIP in `applications/kobalt/exports/` containing the book title, chapter and marked word.

The locally built website installer served its own release metadata and package download. It installed and upgraded the current ZIP through its normal controls in headless Chromium. The folder picker returned a private browser filesystem seeded with the Era Lite’s copied Applications layout and handler files and a firmware filename fixture. The first install registered the tile and made Kobalt the default for EPUB and EPUB3. On virtual Era Lite firmware, a direct launch opened an EPUB 3.0 book named `PocketBook EPUB 3 test.epub3`. Closing the reader saved that exact path in the profile. In a cloned firmware profile with a seeded catalogue entry, tapping its stock Home cover launched Kobalt with `/mnt/ext1/books/Navigation 01.epub3`. Exit Kobalt returned to Home. This exercised dispatch for an indexed book. First-time firmware indexing after USB copy still needs a device check. After the test restored the previous defaults, the upgrade preserved them, the per-book handler file, a book and a profile file.

On Era Lite firmware `U710_6.11.2124`, the current ZIP passed four alternating reading sessions with PBReader. PBReader counted 32 pages. Kobalt counted 72 pages on its first close and 71 on its second. After each switch, the displayed words matched the saved EPUB passage, including a return to the previous chapter. Both readers exited normally. In an earlier run PBReader exited with signal 11 during teardown after displaying and saving the expected passage.

On Era Lite firmware `U710_6.11.2124`, ZIP `5bb90b70e64f0b71cbd39fc0096ab48ff453185314c8b777dfb7c138f5611a08` showed the book cover on the firmware lock screen. Kobalt accepted a page turn after unlock. The stock power-off viewer loaded Kobalt’s cover bitmap, which contained the “Powered off” label. The virtual display capture did not show that final frame. Selecting Stock restored the previous lock bitmap and power-off logo selection. An earlier build also displayed the Card design on the lock screen. A physical shutdown is still needed to check the panel.

The Era Lite firmware test also found the open book path in the InkView current-book marker. Tapping Exit in Kobalt cleared it. Asking the process to close through its local socket also left the marker absent. Neither action tests the firmware’s power-off and startup sequence.

PocketBook build 1512 from `c4844925` (ZIP SHA-256 `205f7bb81d4b985f3f608f3dc02a08887e58cf85f3fa783e9d236087e4a82171`) opened two EPUBs on each firmware in the table. The second launch returned successfully, the first process stayed alive, and the firmware current-book marker changed to the second EPUB. Each run preserved a replacement stock lock bitmap, removed Kobalt’s previous power-off bitmap and closed normally. These checks launched the packaged executable directly.

On virtual Era Lite firmware, a temporary database write failure kept the first book open. The firmware displayed Retry after the second process exited. Once storage accepted writes again, tapping Retry in the existing task opened the requested EPUB. Repeat the test from the stock Home tile on hardware to check focus and physical refresh.

Native checks verify that saved Kobalt artwork and per-book privacy settings do not override the firmware screens on PocketBook. Upgrade checks restore a bitmap installed by an older build and preserve a bitmap changed in PocketBook Settings.

## Era Lite hardware checks

- Install through the website over USB. Open Applications after disconnecting. Check the tile name and both the idle and selected icons.
- Launch an EPUB from Home with another Kobalt book open and a failed save pending. Verify that Retry is visible in the existing task, restore writable storage and tap Retry. Check that the selected EPUB opens and exits to Home.
- Open two different EPUBs from PocketBook, including one while Kobalt’s Library is open. Check the title and the destination after closing each book. Turn off EPUB handling in Settings and try both the previous default and Kobalt from Open with.
- Compare the same EPUB, chapter, font settings and Library folder on the fork and the candidate. Start each run after indexing and pagination finish. Film the button and panel together. For page turns, menu opening and Library paging, measure from the press to the first changed pixels and to the settled frame. Alternate builds and compare the median and slowest of ten repetitions per action. Record the steps for any stall.
- Check upper and lower page buttons upright, upside down and in landscape. Repeat with custom actions and orientation lock. Check the stock Home and power keys.
- Sleep and wake on a known passage. Check that the stock lock and power-off artwork survive an upgrade, page turns and closing the book. After power-on, check PocketBook’s selected startup destination.
- With both frontlight schedules active, adjust brightness and then warmth in separate runs. Check which schedule stayed on.
- With Wi-Fi off, start a manual sync or dictionary download and check the firmware prompt. Try automatic sync with an unavailable network while turning pages. Repeat with Wi-Fi already on and check that it stays on.
- Read forward in one reader and back a chapter in the other, using different font sizes. Compare the first visible passage after each handoff. Mark the book finished in Kobalt and check the status in PocketBook Home.
