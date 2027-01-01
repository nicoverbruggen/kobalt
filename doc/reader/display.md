# Display refresh

- Closing a footnote panel requests a full screen refresh to clear the popup and the selected link, as closing the dictionary does.

- Automatic clock and reading-estimate updates repaint only the changed header and footer pixels. They do not use the page-turn refresh policy for images or colour. The clock updates each minute in every slot, including a custom layout.

## BOOX refresh policy

- On BOOX, Android uses a separate refresh policy.
  - With Standard, light-background text turns request REGAL for the reading body. Changed header and footer content uses GU in separate rectangles, leaving unchanged content outside those rectangles. Controls use GU throughout the app, including the Library and book-opening screen.
  - System > Nitpicks > Page turn refresh strength is available when Android can use the BOOX refresh API. Standard keeps the existing refresh modes. Strong requests GC for the changed reading area on completed turns, including turns away from images. Header and footer updates still use GU. The cleanup interval still controls whole-screen GC requests. The BOOX API takes a region and waveform. Firmware controls how the panel applies them.
  - Returning from a book keeps the previous frame visible until Android restores its system bars and the Library has its final layout, then requests cleanup. A requested cleanup covers the whole Android surface with GC.
  - Tapping the centre of the page to dismiss the reading menu requests this cleanup, as on Kobo. For a full clean, Kobalt requests a one-shot GC when the firmware supports it and falls back to full-surface GC otherwise. Kobalt changes its own EinkWise profile only when you choose **Apply** in the [BOOX refresh dialog](android.md). These Android rules do not change Kobo page turns.

## Kobo page turns and screen flashes

The shared reader decides when to request a screen cleanup and supplies refresh intent for text, covers and reading pages. Qt supplies the painted damage. The page also supplies image and colour regions from both pages and can request a sweep for a completed turn. Kobo maps those requests to its native waveforms, update modes and batching while Nickel owns the display.

- Kobalt paints one completed frame per page turn. Ordinary turns use Kobo's reading policy for the detected display backend.
- On firmware 4's i.MX backend, Kobalt queries Nickel's hardware capabilities and the native DisableRegal setting. Standard uses partial REAGL when Regal is supported and enabled, or partial GLKW16 in dark mode when Eclipse is supported. Other i.MX revisions use driver-selected automatic updates.
- On firmware 4 with the mxcfb v2 display hook, Kobalt skips the black frame that Kobo sends when switching between portrait and landscape in the reader. The first painted frame uses the normal refresh policy. This works with page animations turned off in Settings.
- With Standard, ordinary MediaTek page turns use partial GLR16/GLRC16 or dark GLKW16 in one submission. Unknown backends keep Kobo's automatic policy.
- Standard turns on i.MX and unknown backends use one whole-screen update with their existing mode and waveform. On MediaTek, a page turn with a large image or with colour refreshes the whole screen once in full update mode using the reading waveform for that content.
- The full update can drive pixels whose values stayed the same, depending on the waveform. A turn uses this full update when the outgoing or incoming page has a loaded image covering at least 10% of the reading image. A loading outline does not count towards this threshold. On colour devices, any colour region also uses it, including coloured text and backgrounds, and so does a page with coloured highlights.
- Page turns do not request a cleanup for pictures, coloured book content or highlights. Adding, changing or removing a coloured highlight still cleans up its area. Requested cleanups use GC16, GCK16 in dark mode and GCC16 for colour.
- Entering dark mode requests one whole-screen cleanup. On MediaTek in light mode, opening the plain reading bars uses one screen-spanning partial text update, even on illustrated pages. The bars appear together and unchanged pixels between them stay as they are. Bottom panels keep localized updates.
- Opening the menu in dark mode requests one whole-screen cleanup.
- Closing the menu with a tap on the page or the title requests one full cleanup to clear ghosting. In dark mode, returning from the menu also requests cleanup when it closes another way.
  - In light mode, closing a reading-menu panel another way, or jumping from Chapters or Search, does not flash.
  - Jumping from Chapters, Navigate preview, Bookmarks, Annotations, Saved Words, Search, Links or Return to page keeps the open panel visible (with the tapped row highlighted) until the destination page is ready, then transitions directly to the new page in one update without showing the previous page again.
- Closing a book from the reading menu keeps Back highlighted until the library replaces the menu. A sync prompt, finish prompt or save error replaces the menu if the reader needs an answer. Open Settings and appearance panels apply their changes before the book closes.
- Zen Mode is the exception: every way out of its menu requests one full cleanup, and turning Zen Mode on or off requests one when Settings closes.
  - In Zen Mode, opening Chapters or Bookmarks and returning from Settings to the menu submit the whole screen in one update, as opening the reading bars does, instead of one update per group.
- Refresh the screen, on the Display tab, decides which page turns also flash.
  - Smart, the default, flashes on a forward turn onto the first page of a chapter, but only after at least 10 turns since the last flash, so a run of short chapters does not flash on every turn.
  - Every page flashes on each completed forward or backward page turn. Rejected page-turn gestures, including turns past the book edges, do not add a flash. Every chapter flashes at every chapter start.
  - Every 6, 10 or 20 pages flashes on that many turns since the last flash, in either direction. Manually skips scheduled cleanup on page turns.
- Dismissing a visible sync notice requests one full cleanup, including after success, cancellation or a timeout. Sleep and closing keep their own screen handoff.
- Any requested screen cleanup restarts the count and logs a `full-flash` event with its reason. A cleanup on a page turn replaces its animation.
- System > Nitpicks > Page turn refresh strength appears on i.MX EPDC and MediaTek Kobo devices with a working display hook. Standard is the default. With animations off, Strong requests one whole-screen update in full mode with the normal reading waveform. With animations on, eligible turns still sweep. Each band uses partial mode for Standard or full mode for Strong. The selected cleanup frequency still applies.

## Grayscale on Kobo

Grayscale applies to Nickel and Kobalt, including Home, My Books, covers, menus and reading pages. Kobalt loads the saved choice when it checks the profile at startup and after USB access. Switching modes asks visible windows to repaint. Kobalt leaves the book, cover files, cached images and saved highlight colors unchanged.

On a supported MediaTek color Kobo, the Qt Widgets adapter tracks each window's painted region from `QBackingStore::beginPaint` until just before `endPaint`. It converts the RGB channels of those pixels in the raster backing store and preserves alpha. It skips shared images, active painters, unfamiliar formats and scaled stores. Screens drawn outside Qt Widgets, including the boot screen, are outside its scope.

Kobalt keeps the existing refresh requests. On [firmware 4 and 6.1.286258](../nickel-views.md#compositing), the MediaTek backend can use the RGB values to choose a grayscale waveform for automatic updates. The setting does not force a faster waveform. Physical refresh speed and ghosting need device checks.

## Targeted updates

- An already visible layout progress bar repaints only the strip where its fill changes, in either direction.
  - Its border and unchanged fill stay untouched. Values received in the same event-loop pass paint together, and values that leave the fill on the same pixel do not repaint.
  - On MediaTek, percentage-only updates inside an already visible layout progress bar use partial mode in light mode over a text-only page.
  - Showing or hiding the modal, changing its message or layout, dark mode and the full refresh for pictures and colour keep their existing refresh policy.
- Stats keeps unchanged graph data and progress without repainting.
- Text, Layout and Stats use their final position before they become visible. Opening Text or Layout keeps the current book frame until an appearance setting or viewport size changes. Appearance panels keep their position when an unchanged reading state is reported. Chapters and the font picker keep their stacking order. Replaying those states does not repaint the panels.
- Adjacent or split widget rectangles with the same supported refresh policy merge into one submission after Qt finishes painting them. Damage with different update modes or waveforms keeps each rectangle's policy.
- Header and footer changes keep separate damage regions when no page turn is in progress.
- Showing or hiding link highlights repaints the whole page in one refresh, because MediaTek refreshes each page rectangle separately. A change between two sets of highlights updates only their old and new outlines.
- Annotation changes repaint one compact rectangle that covers the old and new marks. Unchanged annotation state does not repaint.
- While a finger drags a selection or a selection handle, each step uses the direct (DU) waveform in partial mode, which drives changed pixels to black or white much faster than the text waveforms.
  - A page turn during the drag keeps its own refresh. The first update after the finger lifts redraws the area the drag touched once with the text waveform in full mode, which restores grey text edges.
- After a handle adjustment, the selection menu reopens 1.5 seconds later with one full cleanup refresh of the screen. Closing highlight mode without an unfinished selection leaves the reading page unchanged. Discarding an edit restores the original saved highlight.
- A destination page arrives with its visible saved highlights and draft selection. They paint together in the first reading frame, including page animations. Opening a book with saved highlights prepares that markup before replacing the opening view. Pages without visible markup keep the ordinary page path.
- Paging Stats, Chapters, Bookmarks or licenses leaves unchanged headings and figures alone. Each opening step paints at once and costs one refresh. A value set when the loading controls appear paints with the current event-loop pass, without a timer. Opening a bottom panel or returning from the font picker keeps the toolbar rules in place.
- Compatible key damage within the visible search keyboard uses one rectangle instead of one refresh per key. Showing an already visible keyboard keeps its stacking order. Unchanged keyboard-only paints skip submission when their pixels already received the same refresh policy. Changed keys and cleanup still refresh.
- Brightness and warmth notices skip unchanged rounded levels.

## Desktop and Android page animations

- In the desktop reader preview and on ordinary Android screens, Settings > Display > Page turn animations is a checkbox, off by default.
  - It enables a 180 ms software sweep with an ease-in/ease-out curve. Sweep replaces stationary columns in the same band order as the e-paper sweep. Update timing follows the active display's reported refresh rate. The effect runs after a tap or completed swipe.
  - It animates the reading body and its highlights; headers and footers stay still. A new touch, hiding the reader or a geometry change ends the effect on the completed destination page.
  - The selection is global and uses the optional `page_turn_animation` preference, with `off` and `sweep` values. Missing or unknown values use Off. Earlier `curl` and `fade` selections load as enabled Sweep. This does not change Kobo's `page_animations` preference.
  - ONYX/BOOX devices keep their native e-ink refresh path. A BOOX-specific native animation is not implemented.

## PocketBook page animations

Page turn animations are off by default on monochrome and color PocketBooks. Kobalt uses the choice saved in Settings > Display. Like the Libra 2, PocketBook shows the light-mode compatibility warning. Eligible text pages sweep in the direction of the turn. Dark mode and screen cleanups use the normal refresh.

## Kindle page animations

On MediaTek Kindles, Settings > Display offers Page turn animations when Kobalt can match the loaded waveform to a file that supports native swipes. The display controller sweeps left or right on eligible page turns. Screen cleanups and updates that paint or erase color use their normal waveforms.

## Kobo page animations

- Page animations use NickelDissolve's runtime compatibility policy.
  - Devices with MediaTek's `hwtcon` display driver show “Animations are fully supported on this device in light and dark mode.” These include Clara Colour, Libra Colour, Clara BW and their Tolino counterparts: shine color, vision color and shine.
  - Devices with the i.MX `mxcfb` interface can also enable animations, with a warning: “Animations are only potentially working in light mode on this device. Turn this off if they do not work correctly.” This includes Libra 2 and Clara 2E, but compatibility depends on the hardware revision.
  - Allwinner devices such as the original Elipsa and Sage use the separate `disp` controller. Kobalt offers the compatibility warning and attempts sweeps in both themes. A blank framebuffer name alone does not enable them.
  - The driver decides availability. Unknown drivers remain unavailable.
- Animations follow NickelDissolve's sweep. On i.MX, dark mode suppresses animations without changing the saved preference. Returning to light mode restores the chosen behavior. MediaTek animations remain available in both themes.
- Text and images below 10% of the reading image can use the sweep. Turns with a large image, colour or coloured highlights skip the sweep at either strength. Colour alone does not trigger this policy on monochrome devices.
- Both the outgoing and incoming pages are checked. Kobalt keeps the final page pixels throughout the turn and does not flash image regions separately after a sweep. These are Kobalt's conservative thresholds, not a claim about Nickel's internal thresholds.
- On MediaTek colour panels, including the Clara Colour and Libra Colour, both sweep strengths keep the reading waveform. Light mode uses GLR16 and dark mode uses GLKW16.
- A failed send or submission wait requests whole-page cleanup. With detailed diagnostics, a successful `page-animation` event records the band waveform in `waveform` and whether the bands used full mode in `full`.
- Animations are off by default. A missing display hook also disables the option. Tolino and i.MX animation behavior still need physical-device validation. `-DKOBALT_PAGE_ANIMATIONS=OFF` removes them from a build.

- The compatibility reference is [NickelDissolve](https://github.com/nicoverbruggen/NickelDissolve) v1.0, built with Qt5 Widgets for firmware 4.
  - Kobalt keeps its own firmware and package requirements. Both Qt5 refresh-policy ABIs can submit page animations.
  - On mxcfb, Kobalt recognizes the 72-byte send request and keeps the original GL16, REAGL, REAGLD or GLKW16 reading waveform. Standard accepts partial updates and Strong accepts full updates. Cleaning flashes, automatic and unknown waveforms pass through.
  - On i.MX, Kobalt places any remaining pixels in the rightmost band and waits 30 ms between sends. On MediaTek, it waits for the driver to accept each band.
  - On i.MX and MediaTek, both strengths keep Kobo's original marker on the last band. Kobalt asks Nickel to skip marker tracking for text sweeps and returns after submission. The reader can accept input while the panel finishes the turn. Pictures, scheduled flashes and repairs keep their usual synchronization.
  - On Allwinner, Kobalt uses NickelDissolve's target of 0.687 inches per GL16 band, with a maximum of 12 bands. Kobalt uses the page width and panel density. This gives the original Elipsa 9 bands in portrait and 12 in landscape. Each band waits for its own frame ID with no added delay. Unknown modes and other rectangles pass through unchanged. Page turn refresh strength is unavailable on this controller.

- Kobalt installs its animation hook when its reader first opens, after startup mods have loaded.
  - It preserves the existing display hook so older NickelDissolve installations keep controlling the built-in reader's animations. The two animation settings are independent. An `animation-hook` event records whether installation succeeded; if it fails, Kobalt leaves its animation setting unavailable.
  - This supports mods loaded at startup. Mods that replace the same hook later without preserving it can still conflict.

## Page buffers

- Ordinary page turns reuse chapter pages and the available font list in memory.
  - If a book resource fails to load after opening, the reader still refreshes usable pages and shows the warning in the footer. The warning does not prevent Settings from closing.
  - Chapter pages update when the pagination or the chapter list changes. A turn with unchanged appearance and viewport skips appearance validation; rotation can change the viewport without opening Settings. Adjacent page images are prepared after the current page is painted.
  - Page images use the byte order of the screen's backing store when the platform reports one, so painting a page copies its pixels without converting them. The Kobo Qt 6 integration reports RGBA bytes at the first window flush.
  - One retired page buffer can be reused when no session or interface holds its pixels. Resize, appearance changes and image-resource changes discard it. The reader starts loading images it finds on adjacent pages. If the reader turns the page before a large image is ready, the reader marks its space with a two-pixel outline on the page background at every screen density. A centred image icon shows that the image is loading. The reader clears the indicator when the image arrives, even if its pixels match the paper. If the transfer or decoding fails, the icon changes to a reload arrow. Tap anywhere inside the failed image to retry. Other taps and swipes still navigate. Holding a placeholder does not open the viewer or select text.

## Time remaining format

- Choose **Time remaining format** under Settings > System > Nitpicks > Progress and time remaining.
  - Detailed is the default. Chapter estimates in the header and footer use the nearest minute in both modes.
  - In Approximate mode, book estimates in the header, footer and sleep screen use the nearest 15 minutes. Halfway values round up. For example, 61 minutes shows about an hour and 78 minutes shows about 1 h 15 min. Below 15 minutes, book estimates use the nearest minute. Positive estimates always show at least one minute.
  - Zero estimates show no time in Approximate mode. The choice does not change reading pace, saved estimates or elapsed reading times. It takes effect when Settings closes and applies to all books.

## Kobo panel refreshes

- The Text panel repaints the alignment row as one region. If two alignment settings produce the same visible lines, the preview stays on screen without another refresh.
- When switching from Bookmarks or Annotations to Words, the tab stays black while the reader loads the list. A fast read shows the list or empty message directly. After 200 ms, the reader shows the available words or a loading message.
- On touch, Navigate selects the tab on release with the blank page outlines and the page or chapter slider, or a progress indicator if there are no chapter jumps. The reader loads the thumbnails in the background and fills the cards together. With the whole book laid out, one request covers all missing visible pages. The worker can prepare them while the screen refreshes.
  - All cards use the same image size, up to 1,048,576 pixels each. On ARM with NEON, the reader averages the source pixels by area for opaque 32-bit pages reduced by up to a factor of two. Other sizes and formats use Qt smooth scaling.

- On i.MX, one paint of ordinary text controls uses one partial update over the changed areas and the space between them. This includes a slider and its value, a Settings tab and its contents, and a dictionary popup and its arrow. The adapter keeps the device’s reading waveform. A separate button press or a later page preview still has its own update.

- On MediaTek, damage inside one panel, such as a slider and its value, refreshes as one rectangle.
  - In light mode, a change inside an open Text or Layout panel, such as a slider row or the font sample, uses a partial update so only its changed pixels refresh. Showing or hiding the whole panel keeps its full update.
  - MediaTek shows each submitted rectangle as its own screen update, so one painted frame is submitted as one update.
  - When a frame changes several separate areas, such as two panels, a panel and its tabs, or the rows of a rounded menu, they become one partial update over their bounding rectangle.
  - Partial mode refreshes only changed pixels, so unchanged reading text between the areas stays as it is. Full mode remains only when the changed areas fill that rectangle.
  - Opening the main reading bars uses one screen-spanning text update so the top and bottom appear together. Flashes, image cleanups and page-turn animation sweeps keep their own updates. The waveform and closing cleanup stay unchanged.
