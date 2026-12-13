# Settings and controls checks

Label `settings`. Build `mac-tests`, then run `ctest --preset mac -L settings` from the repository root. `ctest --preset mac -N -L settings` lists its tests.

These checks cover Settings drafts, apply and persistence, appearance previews, the Light shortcut for dark mode, shared controls, borders, themes and the acknowledgment and license pages.

- The reader prepares Display and Zen before the first reading page. A section receives the reader's settings once its controls are complete, including when a second request arrives during construction.
  - The lazy-page checks use e-reader and phone layouts and cover first-visit state, reuse and closing with an unvisited section. Zen can show account actions and change dark mode before the corresponding full pages exist.
  - Deferred pages receive the reader theme after construction. Prepared controls keep their theme when the book uses the same palette.
- Appearance changes use separate contracts.
  - `appearance::Patch` changes only named fields. `appearance::Requested` holds the complete request without a reading position. `appearance::Displayed` pairs resolved settings with the completed frame revision. `appearance::SavedInput` preserves absent and null fields when restoring persisted input.
  - `AppearanceController` owns preview and apply lifetimes. Model and session checks cover partial edits, persisted fields and render completion. Before completion, displayed and checkpoint settings stay with the old frame. Temporary typography does not replace the original saved appearance in checkpoints.
  - The lifecycle checks exercise the production reader, including preview failures and relayout at the first page of a new chapter. They identify the passage by its canonical position.
- Persistence checks distinguish immediate changes from changes applied when Settings closes.
  - Dark mode, Reading stats, the dense Stats chart and page button actions apply immediately. The profile writer saves them afterward. A failed save keeps the change and shows the settings write error.
  - A saving USB handoff, shutdown or reader disposal waits for a submitted Settings edit. The writer retries a failed edit twice. The book checkpoint uses the new sleep privacy choice only if the global write succeeds. A permanent failure still allows the book position to save. An interactive close offers Retry. USB discard and the USB deadline cancel queued edits.
  - Restore defaults keeps custom interface fonts and weights active until the write succeeds, including after a failed close and retry. The verbose `interface-fonts-applied` event distinguishes the successful restore from closing unchanged Settings.
  - Opening books automatically uses a host reader choice. Turning it off asks for confirmation. Cancelling or closing Settings without an answer keeps it on and writes nothing. Turning it on applies immediately. The gallery captures the confirmation.
- Rendering checks remove the test runner's Accurate pin to exercise the default and transitions at the same reading position.
  - Without a saved choice, the book opens as Fast. Choosing Accurate saves the preference when Settings closes. The check reopens at the same position and checks it again after switching back to Fast.
  - Model checks cover invalid values and precedence among the override, `KOBALT_CHAPTER_MODE` and the preference. Profile checks cover the `rendering_mode` round trip and files without the key.
  - Set `KOBALT_RENDERING_CAPTURES` to an absolute directory to save the six-inch System page and its Rendering choices at 100% and 125% interface text. The gallery also includes those choices.
- Debug mode controls the Debug tab, the Faster choice and the performance fields in the header and footer picker. Turning it off returns Faster to Hybrid. Closing Settings saves `debug_mode`.
  - Evict book cache asks before acting and closes the book on confirmation. The desktop app has no parsed-book cache, so `engine.large-toc` checks eviction itself.
  - The Debug settings gallery uses a temporary diagnostic log. Its size includes a rotated log and updates when the reader clears the log. The gallery captures System and Debug pages, the standby warning and the eviction confirmation.
  - Standby checks cover supported and unsupported hosts, the default, persistence, re-enabling, and confirmation, cancellation and unanswered-warning dismissal.
- `desktop.settingsOpeningCover` checks the saved cover preference when switching directly between books and when opening from the Library. The gallery shows both the cached thumbnail and the logo.
- Themes and shared controls use pixel checks.
  - `component.ui` renders both themes at 212 and 300 PPI. Border checks include fractional scales and pixel offsets. An option row measured before polish uses its look's font. Measuring with Nickel's application font on Kobo can leave a row too short and clip its dialog.
  - Theme comparisons include views built before and after the change. The Stats comparison waits for the visible Activity summary. Light captions and notes use plain ink, dark ones use secondary ink, and disabled rows paint solid in the theme's disabled label color.
  - The desktop preview has a sleep screen. The disabled sleep-screen action check uses a presentation without one in both themes.
  - Prototype theme preferences select Playful, Custom or Classic as described in `doc/storage.md`. A saved `ui_theme` takes precedence. The `playfulTheme` gallery checks preset and palette reuse at normal and 125% interface text, and captures Notebook settings. The palette gallery shows Sage and Sepia in the Library and Zen menu.
  - Preset switches preserve custom icons and palettes. Classic restores IBM Plex Sans while Settings is open.
  - Shared button feedback checks cover arrow placement, passthrough input and automatic dismissal. Page turns leave hidden menu controls alone. Opening the menu brings them up to date.
- Centered choice and confirmation dialogs share the `PopupCard` heading and divider rules.
  - The card supplies a top divider after headings or prose and reuses the preceding list row or section header's bottom divider. This includes nested sections and the first visible row on each page. Lists outside a modal follow their container's divider rules.
  - A footer or pager reuses the last visible list row's bottom rule only when the rows reach the widget bottom. Side-by-side actions share that boundary and stacked actions keep a divider between buttons. Pixel checks include both themes at 212 and 300 PPI, paging, nested sections and short pages that leave blank space above the pager.
  - Plain text balances short lines using the same font measurements as painting. Checks cover orphan lines, line width and text without word spaces. Explicit paragraphs and ordinary wrapping for long prose are preserved. Rows with descriptions gain height when their supporting text needs it. The gallery includes the KOSync matching chooser.
  - Dialog checks cover the first visible layout, artwork, rotation, edits while open and manually sized overlays. Choice and font sheet checks also cover row reuse, resize and dismissal. A backdrop tap dismisses a choice, while tapping its title or padding keeps it open. Short landscape layouts keep every option reachable.
- Zen Settings uses a dedicated page without the section rail. The frontlight and signed-in account cases check which actions appear. Tests use `ZenPage::setHoldInterval` to check early release and completion without relying on the default half-second step.
  - Releasing the hold early keeps Zen mode. Completing it turns Zen mode off in the draft and restores the rail. Closing Settings saves the choice.
  - Zen menu checks cover placement, toolbar and tab visibility, Chapters and Bookmarks, screen cleanup and updates around jumps and Search dismissal. The gallery captures the menu, reading stats, low-battery status line and Chapters. The low-battery capture checks equal spacing at the group edges.
  - Feature visibility checks use an injected reading clock. The reading time tests check Session, Today across books and after deleting activity, and Off with Stats enabled. Hiding Stats keeps collecting reading time. Restoring Stats restores the separate Activity choice. A signed-in account with KOSync disabled makes no connection while opening, reading or closing.
  - Set `KOBALT_STATS_VISIBILITY_CAPTURE_DIR` to save the initial menu for each preference state and viewport for local review. The gallery also captures the feature checklist alongside System settings.
- Text presets and Styling previews have separate checks for persistence, rendering and scheduling.
  - Model and engine checks exercise the example presets, restoring defaults without dropping custom presets, selection identity when typography matches and sample rendering without a book. Opening a book draws no preset tiles.
  - Run `ctest --preset mac -R '[.](fast|hybrid)$'` for the Fast and Hybrid variants of the preset queue, advanced text, global layout, columns, publisher font and optical size checks. The Hybrid preset check pauses the whole-book worker and verifies the selected font after the new layout takes over.
  - Preset tiles stay available during paused engine work when their orientation and font inputs match. Cache checks cover storage and memory limits, one-byte grey pages, exact grey and colour pixels, and missing or damaged files. Identical extracted font bytes across Kobo starts reuse a thumbnail. Replacing a font, even with different bytes of the same length, changes its cache key.
  - The quick-access and All presets checks cover selection, naming, saved order and persistence. E-readers show the Text panel shortcut in either orientation. Landscape phones hide the shortcut but still show previews in Text for new books. The gallery covers preset cards, changed presets, saving and restoring presets, actions and the new-book grid. The `textSample` case captures Text on the cover.
  - Name entry checks include the native keyboard's deselect-before-key sequence. Styling sample checks wait for the old sheet's destruction before selecting controls in the reopened sheet.
  - Background samples yield to reader requests queued after them and retry when the reader is idle. `desktop.fastConsecutiveChapterJumps` keeps a 100 ms queue-delay limit with simulated slow rendering.
- Ownership checks cover dismissal and reader teardown.
  - Appearance and Styling previews release their source images on dismissal. Dictionary and footnote panels release their text and layout, retain content while their parent is temporarily hidden and populate again when reopened. These checks establish ownership and behavior. Process RSS and Kobo memory need separate measurements.
  - Teardown checks exercise Settings and Text and Layout previews that are ready or still rendering. They observe child-panel callbacks during reader destruction without relying on an allocator. Coverage is limited to the observed subscriptions.

Physical touch delivery, e-ink refresh quality and device storage latency need device checks.
