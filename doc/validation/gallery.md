# Screenshots and gallery checks

Label `gallery`. Build `mac-tests`, then run `ctest --preset mac -L gallery` from the repository root. `ctest --preset mac -N -L gallery` lists its tests.

These checks cover gallery generation, the completeness and integrity checks, failed workers, the phone frame, the primary-view tour and screenshot-book preparation. The gallery itself is not a CTest test. Build `mac-screenshots` for the full gallery or `mac-light-screenshots` for the primary views; see [Headless tests and screenshots](../building.md#headless-tests-and-screenshots). Both produce PNGs, a checksum manifest and a local HTML gallery. The primary-view test has a 120-second process limit for the complete viewport and theme matrix.

## Workers and filters

Gallery workers run in separate processes with isolated profiles and temporary files. Each worker reuses immutable font setup across its cases. The default worker count uses the available CPUs, up to eight workers. Set `KOBALT_GALLERY_JOBS` to an integer from 1 to 32 to limit concurrent workers. Each worker runs at most 150 cases. Extra batches wait for a worker slot. Each worker has a hang guard, and individual UI actions keep their behavioral deadlines. A failed worker stops the run and keeps the previous complete gallery.

The light gallery, the full gallery and a scene-filtered run have separate output directories. A scene-filtered run writes to `build/screenshots/mac-scenes/`. `KOBALT_GALLERY_SCENE` names gallery cards, which are the `screen` field of each manifest entry, and captures all their pages in every size and theme. The full gallery's manifest records the case that captured each image, so the filter runs only those cases, and each worker stops after its last selected scene. Run the full gallery once before the first filtered run, and again after a change that moves a scene to another case. `KOBALT_GALLERY_CASE` runs named gallery cases instead. A filtered run does not replace the full gallery. No gallery captures Android device screens.

To capture a new screenshot case before the full gallery has a scene index for it, name the case: `KOBALT_GALLERY_CASE=pressFeedback cmake --build --preset mac-screenshots`. The value is a comma-separated list of screenshot case names. An unknown name fails the run. The gallery workers capture every device and theme row of those cases into `build/screenshots/mac-cases/`, with the same capture, checksum and HTML generation as the full gallery, and leave the full gallery as it is. Case selection cannot be combined with scene selection or the light gallery.

## Hostile host

On Kobo, Nickel's application style sheet and Large Print Mode apply to Kobalt's widgets too, and the Mac has neither. `KOBALT_GALLERY_HOSTILE=1` captures the gallery under a host that behaves like Nickel, so that host styling which reaches Kobalt shows on the Mac. It is a test mode only; see `tests/support/hostile_host.h`.

- The host sheet imitates the shapes of Nickel's rules with values that no Kobalt look uses: a background for every widget, colors for dark windows, check box and radio button fonts, slider, scroll bar and text field rules, and property rules for enabled and disabled labels. Its rules reach only Kobalt's windows, because the size of the desktop window around the reader sets the preview scale that test input goes through.
- The host sets `fontScale` to 1.5. Kobo's Qt multiplies a pixel-size font by it whenever a style sheet resolves the font, and the gallery workers do the same. Kobalt's hold from `src/hosts/kobo/common/native_font_scale.cpp` clears it while Kobalt windows are open, as on Kobo. Other runs of the desktop test executable do not install the hold.
- Every hostile capture must equal the normal capture of the same tree. Capture the normal gallery with the same selection first, then run the same command with `KOBALT_GALLERY_HOSTILE=1`. For example, `KOBALT_GALLERY_CASE=dictionary,kosyncManual KOBALT_GALLERY_HOSTILE=1 cmake --build --preset mac-screenshots` compares against `build/screenshots/mac-cases/`.
- The hostile captures go to the selection's directory with `-hostile` added, such as `build/screenshots/mac-cases-hostile/`. The run lists each capture that differs and fails. `differences/` holds each differing capture with the changed pixels in red. A failed assertion under the hostile host is a leak too, usually a layout one.
- It works with `KOBALT_GALLERY_CASE`, `KOBALT_GALLERY_SCENE` and the full gallery, but not the light gallery. A hostile run does not count as a full gallery for the [validation guard](../validation.md#validation-guard).
- Fix a difference where the look is applied, so that the look comes after the host's polish; see `src/ui/style/look.h`.

Known gaps:

- Repaints on e-ink. A stale palette that the next repaint corrects cannot show in a capture.
- Nickel's own widgets inside Kobalt windows, such as its keyboard. The gallery has none.
- A host rule that names a font size wins over the emulated Large Print scale when Qt resolves the font again. Kobo's Qt scales that size instead.
- Captures can depend on the cases that share a gallery worker. Compare a hostile run only with a normal run of the same selection.

## Viewports

All scenes render the production reader or Library widget directly, without the desktop preview or a device frame. Six-inch images are 1072 × 1448 pixels and seven-inch images are 1264 × 1680 pixels, transposed for landscape. The six-inch landscape viewport is 1448 × 1072 pixels. PNG density metadata and manifest entries record 300 PPI.

The phone is 720 × 1600 pixels at 300 PPI, a representative 20:9 screen of about 61 × 135 mm at the reader's design density, not a named handset. In portrait it has a 60-pixel camera band at the top and corners with an 80-pixel radius. The reader fills the band with paper and starts the page below it. The Library starts below the band, as it starts below Android's status bar. In landscape the camera side is letterboxed on both sides, so the phone landscape capture is 1480 × 720 pixels. Phone mode supports 100% interface text only, because the UI is too dense at 125%. These are native host captures of shared widgets with a simulated safe area. They do not validate real Android system-bar and cutout insets, the Android keyboard, density reporting or physical touch input.

## Completeness

The completeness check derives the expected captures from the code. The full gallery expects every scene that has a card title in `tests/support/screenshot_gallery.h` and the three screens of each book in the international catalogue. The light gallery expects the `primaryScreens` list in `tests/integration/desktop/main.cpp`, and a scene-filtered run expects the selected screens. The full gallery does not run `primaryViews`, so a screen in `primaryScreens` also needs a capture in another case. Each expected screen needs light and dark captures at every viewport and 125% interface text at every e-reader viewport. Pages start at 1 without a gap, and light and dark have the same pages at each viewport; 125% text can add pages. A capture of an undeclared screen, viewport or variant fails the run, and a missing capture fails with its screen, viewport, variant and page. The check cannot see a paged screen that loses its last page in every variant, but the paging helper fails an inventory that does not complete its cycle. A case-filtered run and HTML-only regeneration apply the same rules to the screens that they contain.

Captures are sorted before the manifest is written, then checked for completeness, checksums, dimensions and density. Outputs replace the previous complete set only after every capture succeeds. The generator refuses to replace an unrelated directory. HTML-only regeneration verifies the raw bytes against the recorded SHA-256 and decodes each PNG before it replaces the page.

## Viewer

Open `index.html` in the output directory, for example `build/screenshots/mac/index.html`. The page embeds every image and works without the adjacent PNGs.

- The gallery page shows one card per screen. Paginated captures share a card, and size and theme controls change the variant on the existing cards. It starts with six-inch light images at 300 PPI.
- The full gallery captures six-inch and seven-inch portrait, the phone and six-inch landscape, in both themes. E-reader sizes also have a light capture with 125% interface text. The phone supports 100% interface text only.
- Filter sections or search with several words. Reset filters appears when a filter, size or variant differs from the defaults.
- The sidebar lists the filtered screens by group, the same as in [Screen review](../screen-review.md). It marks the first screen in view, and the viewer has its own sidebar that marks the current screen. The sidebar stays open or closed between visits.
- The viewer shows device frames by default: a six-inch Kobo Clara and a seven-inch Kobo Libra. Frames change only the HTML presentation. Turning a frame off shows the same raw image.
- In the viewer, Left and Right move through the filtered captures, Space switches themes and Escape closes the viewer. The 125% text control holds the theme until it is turned off.
- Capture details show the filename, dimensions, checksum and a raw PNG download.
- `manifest.json` lists image dimensions and SHA-256 checksums, Qt and application versions, source commit, modified status and fixture checksum. `scene` identifies the raw capture, and `screen` and `capture_page` group its card and pages.
- The checks do not compare screenshots against golden images. Inspect the generated images before judging visual correctness.

## Fixtures

The Library fixture has 37 invented books and authors with generated covers. It reads no personal library and needs no downloaded books. The export scenes simulate Nickel export support and show the isolated test profile path in the dialogs. Dictionary-management scenes use standalone host capabilities at every viewport, because that tab is hidden in Kobo device previews. Dictionary replies are controlled fixtures, not live downloads. The scanning capture resets and freezes one animation frame.

## Publication tour and screenshot books

The publication tour uses the original Wikisource chapter files for Arabic, Hebrew, Greek, Russian, Armenian, Georgian, Hindi, Bengali, Tamil, Thai, Vietnamese, German, Japanese, Korean, Simplified Chinese and Traditional Chinese. `tests/fixtures/public-domain/screenshot-catalog.json` pins the complete input files. C++ validates both file and chapter checksums before it packages deterministic EPUBs with the original text, source revisions, authors and attribution. Japanese, Korean and both Chinese editions also have vertical-writing variants. These apply writing-mode CSS and do not reproduce the source edition's layout.

`tests/fixtures/screenshot-books.json` pins the Gutenberg editions of Alice, Calculus Made Easy, Moby Dick and War and Peace. The full screenshot target prepares these books with CMake in `build/screenshot-books/`. The performance target also uses War and Peace for its large-book scenario. Both verify cached bytes and reject changed downloads. Gutenberg regenerates its EPUB files, about once a month for Moby Dick and War and Peace, and a regenerated file has a new checksum even when its text is unchanged. Each reference therefore downloads the pinned bytes from an Internet Archive capture of the Gutenberg cache file. Its `archived_from` field names the captured URL. The captures are from 18 to 22 October 2026, and the captured files were generated from 1 to 13 October 2026. The 2 November 2026 regeneration of Moby Dick has the same text, markup, styles and cover, but new generated file names, identifiers and modification date. A changed download still fails preparation until its checksum is reviewed. The reviewed current mathematics and Moby Dick editions have new checksums; their beta-one checksums remain in the references for comparison. Mathematics captures the original equation passage. Moby Dick supplies the dense chapter graph. Embedded-font captures package the existing pinned Amstelvar fixture.

`tests/fixtures/perf-notes.epub` is a 2 KB synthetic book for the footnote performance scenario: one "long note" reference and the same sixty-paragraph note as the link fixture in `tests/support/book_fixtures.h`. `tests/fixtures/kobalt-benchmark.kepub.epub` is the Type Tester text with its own title, ★ Kobalt Benchmark, its own identifier and a generated cover that reads "Kobalt Benchmark". The performance scenarios use it, and the Kobo evaluation packages install it, so a device run never shares a book, reading position or KOSync document with the reader's own copy of Type Tester. Its SHA-256 checksum is in `tools/eval/scenarios.json`. Ordinary native tests remain offline.

Firmware light, Bluetooth, native sync and operating-system dialogs and pickers stay outside the host gallery and need separate platform validation.

## Browser check

The browser regression check is `node tests/integration/desktop/screenshot_gallery.mjs build/screenshots/mac/index.html` from the repository root. It needs an installed Playwright module and headless Chromium. Set `PLAYWRIGHT_MODULE` to an importable module name or file URL and `KOBALT_CHROMIUM` to an executable when they are not available through the normal installation. It does not run a device or open a visible browser.

## Reproducibility

The book fixture and the inputs that change between runs are fixed:

- The clock. Gallery workers give the reader a local time of 14 November 2026 at 09:00, which also dates new bookmarks and annotations. Each read of the clock adds one millisecond, so marks made one after another keep their order until they are saved. Saved dates keep whole seconds, so after a reload such marks fall back to page order. Other native checks keep the real clock.
- Bookmark dates. The primary views, the reading tour and the pinned bookmark cases reload their first bookmarks with a fixed creation date before they capture the list. Bookmarks added later take the date of the fixed clock.
- Free space. Dictionary and Debug settings captures show a fixed 32 GB instead of the free space of the development disk.
- The text cursor. Gallery workers turn off cursor blinking, so focused text fields always show the cursor.
- The text preset preview. Text preset captures wait for the settled preview.

Capture delivers pending layout and paint events before it renders the visible frame. Host Qt rendering can still affect pixels, so compare runs with the same environment. The manifest records image dimensions and SHA-256 checksums, book identity and checksum, application version, Qt version, source commit and modified status. Equal inputs should produce equal images. Compare manifests to detect changes, then inspect the affected images. No golden images are checked into the repository, and image equality does not establish functional correctness.

The footnote corpus scenes use the checksum-pinned Gutenberg editions of Calculus Made Easy and War and Peace. Calculus samples open the unmodified EPUB with automatic recognition of its labeled Gutenberg note paragraphs and Kobalt note styling. They show explanations, citations, equations, cross-references and the page after references whose notes can be delayed. The captures include the original publisher border as an input, not as a sample-specific override. War and Peace samples retain its original inline asterisk notes, which have no links. The gallery labels these limits explicitly.

The `formattingWarning` case uses a focused synthetic chapter to capture the current-page warning in the reading menu and its notice. It verifies that the warning disappears on the following supported page.
