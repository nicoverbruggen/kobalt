# Display refresh checks

Label `display`. Build `mac-tests`, then run `ctest --preset mac -L display` from the repository root. `ctest --preset mac -N -L display` lists its tests.

These checks cover page animations, refresh policies and regions, pixel damage, preview painting, paint batching, the Library theme surface and the BOOX frame transport. `platform.page-animation` and `platform.page-transition-native` check policy and submission with fake display calls. The `boox` checks use the Android frame transport and queue. `ui.booxAppCanvases` repaints a visible canvas while the activity is inactive. It checks that a rejected clean frame and new partial damage reach the Surface when the activity resumes.

`ui.pagePaintsPaperAroundBody` compares reading and sleep snapshots with paper drawn under opaque, undersized, translucent and high-DPI body images. It checks a clipped, mirrored widget render and the placeholder shown during a slow rotation.

`ui.navigationPressKeepsDamageInItsTab` checks that pressing or cancelling each bottom tab repaints only that tab's column, with a panel open or closed and in both themes. It uses a native backing store so a graphics proxy cannot hide broad repaint requests.

For the reader panel checks, also run `ctest --preset mac -R '^(component.ui|desktop.(settingsTextPreviewPages|savedWordsLayout|savedWords|navigation|hybridNavigateHandoff|fastFirstNavigateJump))$'`. Check Left and Auto on a left-aligned paragraph after editing a preset. The press and the alignment row can refresh separately. Justify must still repaint the preview if it changes the text. Switch from Annotations to Words with an empty list and with a saved word. Check that a quick read skips the loading message and a late reply cannot reopen a closed tab. Open Navigate and check that blank page outlines cover the reading page on the first refresh. With a complete layout, the slider and swipes must work while the thumbnails load. With Hybrid still counting, leave Navigate open and check that the slider replaces the indicator without another tap. The cards must fill together.

`ui.navigationRefreshKeepsOverlayAndPanelPolicies` checks that a combined panel and navigation update keeps full refresh outside the visible tabs. Overlays and hidden navigation do not receive the tabs' partial policy. On MediaTek the adapter then submits the frame as one partial update; the Qt5 adapter check (`pewter.qt5-refresh`) verifies that through both firmware policy-list ABIs, and that a paint cut into one rectangle per row by a rounded mask is one update too. The separate i.MX checks in both adapters cover split control paints with an extra zero policy over the whole area. On a Libra 2, check that unchanged text between the slider and its value does not flicker.

A completed frame that closes the active panel while keeping the reading controls publishes a one-shot dismissal. This includes the selected tab and the Chapters close button. The display adapter submits the restored panel area and deselected tab together. Proven text-only pages use partial mode; image and dark cleanup retain the stronger policy. The helper and Qt5 adapter checks cover combined submission, one-shot consumption and repair precedence. `lifecycle.navigationDismissalWaitsForPanel` checks immediate and delayed appearance dismissal and distinguishes closing a panel from switching tabs.

`desktop.softwarePageAnimations` exercises the software sweep in the desktop preview presets. Use `KOBALT_GALLERY_CASE=androidPageAnimations` to capture only the Android page-animation views. The display-rate lookup uses the window handle with a primary-screen fallback, so it stays compatible with the prepared Qt 5.2.1 Kobo SDK.

The widget keyboard batches key release with the editor change. On MediaTek in the light theme, ordinary edits confined to the visible keyboard and its editor use one partial update. Whole-keyboard changes, unrelated panel damage and dark cleanup keep their existing policies. The model checks cover the damage boundary; `pewter.qt5-refresh` checks the combined submission through both policy-list ABIs. Physical typing latency and ghosting require a device check. Nickel's keyboard on firmware 4 does not use that policy. A modal editor and that keyboard can share one top-level owner, so key damage forms its own update group. `ui.keyboardDamageStaysApartFromEditor` checks that a keypress does not merge the edited text and the key into one rectangle over the page between them. On firmware 4 in the light theme, the editor that Nickel's keyboard serves refreshes its text in partial mode, as Nickel refreshes its own keys; `component.ui` checks that keys and window-sized policies keep their own mode.

## Image dithering

Use `pewter.qt5-refresh` and `pewter.native-ui` to check the painter hint or ordered dithering flag through the final display submission. Include the Qt 5 narrow policy list and the Qt 6 delayed compositor lookup. Check that cleanup still uses the original waveform and that an unrelated window, a status update and the next text page keep their own policies.

On hardware, compare the light gradient in Trevelyan's Type Tester in the gallery, editor, sleep cover, image-only page and image viewer. Check sleep from a text page and from an open image. Pan and zoom, then turn away from the image to a text page. Check a mixed page and a colour panel separately. A framebuffer screenshot precedes hardware dithering, so inspect the panel or the controller's working buffer.

## Qt6 book openings

On MediaTek, Home and My Books can send two updates for one book. In My Books the press sets ScreenFlush and CanCollide. The release sets only CanCollide. On firmware 6.1 Home sets ScreenFlush, CanCollide, Direct and AutoImage on both updates of a single book. When Kobalt accepts the book, the reader or loading screen replaces the highlight. The adapter defers only the matching release of the same tile in the active window. A cancelled opening repaints the tile. When the reading page replaces Home without a loading screen, its full AutoImage cleanup sets ScreenFlush so Nickel can submit it immediately.

On a colour panel with Kobalt selected, the first Home update under a single press uses Direct and partial mode for the black outline. AutoImage would refresh the colour cover as well. A release outside Kobalt keeps the native image policy. Check the outline on a colour cover, release outside the cover and check the cover again after closing the book.

Firmware 6 [prepares the reader before pushing it](../nickel-views.md#push-and-pop). When Nickel hides the stack, Kobalt keeps the selected grid hidden until the page changes. This avoids showing My Books twice. Use `pewter.native-ui` to check the update requests and the return to My Books. On a device, check the flash count and the grid after a quick opening, a slow opening and cancellation.

## Qt5 refresh adapter

On i.MX and MediaTek, Nickel can clear the pressed book while Kobalt opens it. In My Books this refresh can block the UI thread. Kobalt keeps the press feedback and lets the loading screen or the reader replace it. The adapter skips only the next matching release in the active window after Kobalt accepts the book. My Books clears a row or tile with an ordinary update. Home uses a direct update for both paints. When the reading page replaces Home directly, Kobalt submits its full cleanup immediately. A visible loading screen keeps its normal handoff.

Check Home, My Books cover view and My Books list view. Verify that the press stays visible until the page or loading screen appears. Cancel an opening and check the cover again. `pewter.qt5-refresh` checks both flag widths, cancellation, unrelated updates and the first page cleanup.

On i.MX and MediaTek, open System > Nitpicks > Page turn refresh strength. Compare Standard and Strong in both themes with page animations on and off. Check that Strong persists after reopening the book. With animations off, Strong should request one full-mode reading update. With animations on, check that eligible text turns sweep and `page-animation` reports `full` only for Strong. On i.MX, dark mode must still suppress sweeps. Check that scheduled cleanups replace sweeps at either strength. Only a physical display can confirm flashing and ghosting.

On an original Elipsa, turn a text page forward and back in both themes with Page turn animations on. Check for a complete sweep without missing bands, then repeat with a scheduled cleanup. With detailed diagnostics, check that `page-animation` reports 9 bands in portrait and 12 in landscape. If the result is `invalid`, Kobalt could not read the display request or its rectangle. Check whether the kernel allows `process_vm_readv` on the reader's own process. Compare `send_ms` and `wait_ms` on successful sweeps to measure time in the driver calls. Use video to check when the last band settles. Turn animations off and check that ordinary page turns resume.

On mxcfb v2, the firmware can send a full automatic update after the screen turns and before Qt flushes its new backing store. The adapter check covers that gap and the first paint. On a Libra 2, check both directions while reading and confirm that the page appears without a black frame.

Opening a note repairs visible colour highlights on the dimmed page. Repainting that same background during typing keeps the normal text refresh. A change to a highlight can still request a repair. Highlights covered by the note field or Nickel keyboard keep their pending cleanup until the page is exposed again. Both Kobo adapters use this rule, and the Qt5 adapter check exercises it through both policy-list ABIs.

The Kobo test `pewter.qt5-refresh`, in `tests/pewter/refresh_qt5.cpp`, drives the production Qt5 refresh adapter through both policy-list ABIs, against the firmware Qt 5.2.1 libraries of the prepared Qt5 image. It also checks that a selection drag uses the direct waveform in partial mode, and that the next update redraws the dragged area once with REAGL in full mode. The Qt6 adapter applies the same rule without a pewter check, and the physical refresh speed is not measured. `bash cmake/kobo/build.sh qt5 --check` builds and runs it with the [Kobo adapter tests](kobo.md#pewter-the-fake-nickel).

## Android display checks

Use the `KobaltBOOX` log to identify the selected transport and any initialization or submission failure. On BOOX, Qt uses a SurfaceView. Kobalt calls `Surface.addEpdc` before the frame flush. Check REGAL for text, GU for other partial updates and GC for cleaning. Only a physical panel shows whether it flashed. Pending requests retry while the app is active. Pausing the activity or losing focus clears the target surface.

On other Android devices Qt uses a TextureView so the reader can apply its warmth filter. Check the Library after closing a fullscreen book and after rotation. The Library retains the reader frame until the system-bar insets settle or 1.5 seconds elapse, then requests GC. Only the Library draws rules beside the status and navigation bars.

## Device results and limits

These are synthetic policy, submission and transport checks. They do not resolve firmware symbols or verify physical panels, waveforms, pixel smoothness or Android inset timing.

A Pixel 9a confirmed the light Library background and system-bar icon contrast after deployment. Dark-theme system-bar icons still need a physical-device check. A BOOX device run confirmed that the loading caption and progress bar fit the display and that the Library settles at its correct inset size. Its book-to-Library recording still shows brief blank or repositioning frames. The native handoff checks do not cover Android compositor timing, so the return transition remains an open device issue.

Page-content metadata has one codec shared by the renderer and display helpers. It distinguishes unknown regions from inspected empty regions, clips coordinates to the page and retains the existing text-only fallback for missing or malformed records. Model checks cover these distinctions, partial malformed records, illustration identity and isolation between completed image copies. The engine checks retain the encoded metadata comparison between page pixel formats. Shared reader code uses semantic predicates instead of metadata keys.

Dark-mode eligibility checks cover the detected i.MX and MediaTek backends, unavailable hooks, persisted dark mode and theme changes through Settings and Light. They verify that the animation checkbox retains its saved value and still permits changes in dark mode. The transition and low-level submission checks reject i.MX dark sweeps, including a stale turn direction, while MediaTek keeps both themes. The Qt5 adapter check covers the light-only i.MX behavior through both policy-list ABIs. These checks do not establish a board-revision mapping or physical animation timings.
