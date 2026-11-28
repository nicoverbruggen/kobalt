# Native validation

Use a prepared native Qt 6.11 or newer Qt 6 SDK. Configure once as described in [Building](building.md). The examples below use Mac; Linux has corresponding `linux` presets. Desktop defaults to sensorless orientation. Enable `KOBALT_DESKTOP_SENSORS` for sensor lock/debounce and borrowed-sensor handoff checks; the default suite retains manual rotation and sensorless lifecycle assertions. Run the commands below from `platforms/desktop/`. They use this checkout's code, assets and incremental cache. No device, firmware, Python or private service is required.

This file holds the everyday commands, the guards, the test inventory, the book fixtures and the feature coverage with its gaps. The detail for each feature area is in its own file under `doc/validation/`, listed in [Area checks](#area-checks).

## Everyday commands

| Task | Build | Run or output |
| --- | --- | --- |
| Light app checks | `cmake --build --preset mac-light-tests` | `ctest --preset mac-light` |
| Light gallery | `cmake --build --preset mac-light-screenshots` | `build/screenshots/mac-light/index.html`, relative to the repository root |
| Fast checks | `cmake --build --preset mac-fast-tests` | `ctest --preset mac-fast` |
| All native checks | `cmake --build --preset mac-tests` | `ctest --preset mac`, or `cmake -DPRESET=mac -P ../validation-record.cmake` to build, run and [record](#validation-guard) the pass |
| Integration checks | `cmake --build --preset mac-tests` | `ctest --preset mac-integration` |
| Screenshot gallery | `cmake --build --preset mac-screenshots` | `build/screenshots/mac/index.html`, relative to the repository root |
| Interactive app | `cmake --build --preset mac` | Open `build/desktop-mac/Kobalt.app` manually |

- Use the light lane for routine UI changes.
  - It checks startup, opening and paging, saved reading position, error handling, storage diagnostics and gallery integrity.
  - Its primary-view tour checks Library, reading, chapters, statistics, text and font controls, layout, settings, bookmarking, search and saving an annotation in both themes and reader sizes. The light gallery captures that tour without downloading books.
  - It does not replace lifecycle, migration, corpus, platform or full feature checks.
  - Before a beta release, run all native checks with `KOBALT_TEST_ALL_VARIANTS=1` and the full gallery, followed by the required platform validation.

Gallery workers, scene filters and their limits are described in [Screenshots and gallery](validation/gallery.md).

### Desktop memory checks

Use the sanitizer presets for bug fixing and regression testing. The suite covers startup, reading, the opening logo, the reader lifecycle and desktop annotation tests. Highlight and reader session tests run in both Accurate and Hybrid modes. It also runs `engine.epub-compatibility`, `engine.image-proportions` and `engine.document-cache`, which hold cases that only an instrumented engine reports: reads after a malformed GIF, a division by a zero image side and a use after free in the name tables. The tests run headlessly with local fixtures and temporary profiles.

- AddressSanitizer detects invalid memory accesses in the paths the tests execute. Its allocator made the uninitialized opening label fail consistently in the regression case. It does not detect every uninitialized read.
- UndefinedBehaviorSanitizer's `vptr` check detects operations on C++ objects whose type or lifetime is invalid.
- A report from either tool fails the test. The presets instrument Kobalt's desktop code, the tests and the Blaze engine.
- The engine is a separate build, so `dependencies/local-engine.cmake` adds the address and division checks to its flags when `KOBALT_SANITIZE` is on. It has no `vptr` check.
- The presets reuse the prepared Qt SDK and dependency libraries, which stay unchecked.

Save the failing test name and the first Kobalt stack frame. Fix the cause and rerun the same test, followed by the affected suite. Use the ordinary build for timings. Before testing a Kobo startup change on a physical device, exercise the target package on matching firmware in a disposable test environment.

#### Mac

Run these commands from `platforms/desktop/`. Select the same Qt SDK as the regular Mac build.

```sh
cmake --preset mac-sanitize -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"
cmake --build --preset mac-sanitize
ctest --preset mac-sanitize
```

For an individual reader UI or lifecycle case, use `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ctest --test-dir ../../build/desktop-mac-sanitize -R '<test name>' --output-on-failure`.

Apple Clang's AddressSanitizer on this Mac does not include LeakSanitizer. To inspect the opening test separately, build `kobalt-reader-ui-tests` in the regular Mac Debug build and run it under the macOS leak checker:

```sh
QT_QPA_PLATFORM=minimal:enable_fonts:freetype QT_STYLE_OVERRIDE=Fusion \
  TMPDIR="$PWD/../../build/desktop-mac/test-tmp" \
  leaks --atExit -- ../../build/desktop-mac/kobalt-reader-ui-tests openingLogoSplash
```

Read the test result and the leak summary. Zero reported leaks describes that process at exit. The tool can report limits on the memory it could inspect.

#### Linux and CI

Run from the repository root to use the pinned kobuild Linux image:

```sh
KOBALT_NATIVE_SANITIZE=1 bash platforms/ci/native-tests.sh
```

- The Linux preset also enables LeakSanitizer. GCC uses `-O1` in the sanitizer Debug build to inline small helpers during rendering. Debug symbols, assertions and stack-use-after-return checks stay enabled.
- The command builds in `build/desktop-linux-sanitize/` and runs the cases with the `sanitize` label. Use the runner's `build` or `test` argument to run only that step.
- For an individual reader UI or lifecycle case in an instrumented Linux build, run `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ctest --test-dir build/desktop-linux-sanitize -R '<test name>' --output-on-failure` from the repository root inside the SDK.

CI does not run the sanitizer checks. Run them when you evaluate a release candidate against the previous beta; see [Evaluate a candidate](release-evaluation.md#evaluate-a-candidate). The sanitizer builds also stop on an integer division by zero. x86 traps that division and arm64 returns 0, so a Mac run catches what only a Linux x86 run would show.

- Select and inspect CTest runs.
  - Use `ctest --preset mac -N` to list registered tests.
  - Use `-R` to select a test name.
  - Use `-L` with a group label to select a group: `model`, `engine`, `session`, `desktop`, `resource`, `component`, `ui`, `platform` or `corpus`.
  - Use `-L` with an area label from [Area checks](#area-checks) to select a feature area.
  - CTest does not build tests automatically.
  - A failed test prints its assertion and captured output. CTest keeps the latest run in `build/desktop-mac/Testing/Temporary/LastTest.log`.

## Kindle

- Use the [Kindle build commands](building.md#kindle) for native headless testing and stock-runtime package verification.
  - Native checks exercise the standalone reader, profile persistence, touch handling, display refresh requests and launcher recovery with simulated services.
  - The fake display driver uses the production submission and completion path for MediaTek and Rex. It checks busy submissions, failed waits, the firmware's silent timeout boundary and the positive completion result returned by Rex.
  - The independent ABI fixture records facts from a checksum-pinned KOReader declaration: structure offsets, ioctl values, waveform numbers and swipe flags.
  - It is a static contract comparison, not a captured KOReader execution or a comparison of refresh policy.
  - Kobalt uses AUTO for ordinary partial updates; KOReader also selects REAGL and model-specific waveforms.

- Archive checks exercise package generation without an SDK, including profile and build-cache exclusion, provenance, checksum regeneration, missing files, symlinks and failed generation preserving the previous ZIP. ZIP metadata can vary between runs; these checks do not establish byte-for-byte reproducible archives.
- Model checks map the supported model codes to display family and density, and reject unlisted devices before stock services are stopped.
- Package verification runs the ARM application against the PW5 firmware's stock libraries through QEMU userspace. It uses an offscreen Qt plugin and does not exercise the real Kindle QPA or a firmware kernel.

To independently recheck the ABI fixture, download the [pinned KOReader declaration](https://raw.githubusercontent.com/koreader/koreader-base/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/mxcfb_kindle_h.lua) into `build/kindle-abi/mxcfb.lua`, then run `cmake -DBUILD="$PWD/build/kindle-abi" -DHEADER="$PWD/build/kindle-abi/mxcfb.lua" -P platforms/kindle/compare-abi.cmake` from the root. The script verifies its checksum, compiles its C declarations with a host compiler, and checks the constants and offsets against the fixture. It also reports the legacy, Rex, Zelda and MTK structure sizes. This check does not download dependencies or run firmware.

Verify touch, panel refresh, sleep and wake, and return to the stock interface on physical hardware. USB transfer and standby power also require physical checks.

## Area checks

Each test has one area label in addition to its group and lane labels. An area run is the short loop while you work on one feature. Build `mac-tests`, then run `ctest --preset mac -L <area>` from `platforms/desktop/`. `ctest --preset mac -N -L <area>` lists the tests of the area. `-L` takes a regular expression. No area label contains another label, so the plain name selects only its area.

| Area | Label | Covers |
| --- | --- | --- |
| [KOSync](validation/kosync.md) | `kosync` | Accounts, automatic and manual sync, Wi-Fi connection and release, the Wi-Fi power saver and indicator, sync settings |
| [Screenshots and gallery](validation/gallery.md) | `gallery` | Gallery generation and integrity, scenes, viewports, screenshot books and the browser check |
| [Performance and evaluation](validation/evaluation.md) | `evaluation` | Performance timings, release-evaluation tools, the evaluation lock, scenario steps and the measured Mac loop |
| [Reader chrome](validation/chrome.md) | `chrome` | Header, footer, status strip, clock, time remaining and the return header |
| [Brightness](validation/brightness.md) | `brightness` | Light gestures, light feedback and the Light panel |
| [Display refresh](validation/display.md) | `display` | Page animations, refresh regions, paint batching and BOOX frame transport |
| [Viewport and orientation](validation/viewport.md) | `viewport` | Rotation, orientation handoff, viewport changes, alternate layouts and safe areas |
| [Library](validation/library.md) | `library` | Onboarding, folders, covers, list and grid layouts and finished books |
| [Input](validation/input.md) | `input` | Gestures, holds, press feedback, page buttons, navigation, word selection and the restored input and paint checks |
| [Links and search](validation/links.md) | `links` | Links, footnotes, direct taps and search |
| [Bookmarks and annotations](validation/annotations.md) | `annotations` | Bookmarks, pinned bookmarks, highlights, notes, annotation storage and export |
| [Dictionaries](validation/dictionary.md) | `dictionary` | Lookup, dictionary search, downloads and dictionary controls |
| [Fonts](validation/fonts.md) | `fonts` | Font pickers, font sources, KF variants, embedded fonts and font memory |
| [Typography and page layout](validation/layout.md) | `layout` | CREngine layout, columns, page spacing, paragraph adjustments, book normalization and the literary corpus |
| [Images](validation/images.md) | `images` | The image viewer, image proportions, SVG limits and the image policy |
| [Progress and statistics](validation/progress.md) | `progress` | Progress percentages, chapter progress, finish prompts, progress choices, pace, word counts and Activity |
| [Storage and history](validation/storage.md) | `storage` | Profile storage, saves at close, record writers, migrations, reading history and the main-thread guard |
| [Sleep, USB and power](validation/sleep.md) | `sleep` | Sleep screens, sleep and wake, USB, shutdown and power screens |
| [Kobo adapters](validation/kobo.md) | `kobo` | Startup recovery, Nickel adapters, native dialogs and Qt5 compatibility; pewter, the fake Nickel, in the Kobo SDKs |
| [Diagnostics](validation/diagnostics.md) | `diagnostics` | Diagnostic logs, crash reports and standby diagnostics |
| [Settings and controls](validation/settings.md) | `settings` | Settings drafts and persistence, appearance settings and shared controls |
| [Widget keyboard](validation/keyboard.md) | `keyboard` | Keyboard layouts, case, accents and lifetime |
| [Startup and reading](validation/reading.md) | `reading` | Startup, opening, reading, opening errors, sessions and archives |

`build` is a group label and also the area label for the build tooling checks. [Building](building.md) describes them.

- Register and document a new test.
  - Configuration fails when a test has no area. `kobalt_test_areas` in `platforms/desktop/CMakeLists.txt` maps test names to areas; the first matching pattern gives the area.
  - Add a new test to that list.
  - Put a one-line comment above its test function, or above `main` for a whole-executable test, that says what it checks.
  - The area file keeps an area summary and the facts that the test code does not show: limits and gaps, environment variables and capture switches, diagnostics, firmware notes and rationale. Do not list each assertion there.

## Validation guard

The full native suite, the full gallery and Kobo packages take minutes. A pass stays valid until a build-relevant file changes. `platforms/validation-record.cmake` records passes and reports them.

To run the full native suite and record a pass, run this from the repository root:

```sh
cmake -DPRESET=mac -P platforms/validation-record.cmake
```

- The command builds `mac-tests`, runs `ctest --preset mac` and records the result if it passes. It exits with the status of the step that failed.
  - Use `-DPRESET=linux` on Linux.
  - Add `-DARGS="-L;model"` to run and record that selection instead.
  - `-DJUNIT=<file>` also writes a JUnit report.
  - A plain `ctest --preset mac` run is not recorded, because CTest has no step that runs after its results are known.
  - The launcher's full-suite action and the release profile of [Release evaluation](release-evaluation.md) run the full suite through this command, so their passes count.
- The full `screenshots` target records itself when a complete capture finishes.
  - Captures filtered with `KOBALT_GALLERY_SCENE` or `KOBALT_GALLERY_CASE` are not recorded.
- `platforms/kobo/build.sh` records each package with its target, logging choice and explicit `KOBALT_RELEASE_VERSION`.
  - A publication build, which sets `KOBALT_RELEASE_VERSION`, also records its commit, because the package shows it.
  - A validation build does not, so a new commit of the same sources does not need a new package.
  - `--check` builds are not recorded.

- A record contains the run, its options, a tree hash and the time.
- Native passes are specific to their variant mode.
  - Native records distinguish `variants=representative` (the default) from `variants=all` (`KOBALT_TEST_ALL_VARIANTS=1`). Both records can exist for the same tree.
  - A representative pass does not satisfy an all-variant check or block its run.
  - Old native records without a variant mode prove neither mode.
- The tree hash covers tracked files and untracked files that Git does not ignore.
  - It leaves out `doc/`, all other Markdown files, `.claude/` and `build/`.
  - The same content gives the same hash whether it is committed, staged or only in the working tree.
  - If a file changes while the run is in progress, the run is not recorded.
- Records stay in `build/validation/` of the worktree that ran.

- Check whether the current tree passed with `cmake -DMODE=check -DRUN=ctest:mac -P platforms/validation-record.cmake`.
  - Prefix that command with `KOBALT_TEST_ALL_VARIANTS=1` to check release coverage.
  - Other run names are `gallery:mac`, `kobo:qt5` and the other Kobo targets.
  - `-DMODE=hash` prints the tree hash.

- The optional local Claude Code hook can call `cmake -DMODE=hook -P platforms/validation-record.cmake` before each Bash command.
  - Keep its configuration in the ignored `.claude/` directory; the repository does not install the hook.
  - It refuses a full `ctest --preset mac` or `linux`, the recording command above, a full gallery build and a Kobo package build when the record shows that this tree already passed. Its message names focused label runs instead.
  - To run one anyway, put `KOBALT_REVALIDATE=1` before the command.
  - Runs with `-L`, `-R`, `-E`, `-N` or another test selection, filtered galleries, `--check` builds and the launcher's own tests always proceed.
  - The hook allows a command that it cannot read with certainty, and a run whose output directory is missing.

## Main-thread guard

`src/support/main_thread.h` enforces the rule that a page turn never waits for storage. The reader registers as interactive while a tap can turn the page. A storage write or wait on another thread violates the guard when it runs on the main thread during that time, unless an `AllowBlocking` scope names a reason. Sleep and host checkpoints use such scopes.

- Guarded operations report themselves. They include profile database calls, synchronous record writes and flushes, JSON, bookmark, highlight, sleep-snapshot, dictionary and annotation-export files, and Nickel progress and reading-time writes on Kobo.
- Diagnostic timing and durability follow the event type.
  - Normal diagnostics retain events in worker-written batches without a sync for an activity-only batch. A warning, an error or a lifecycle flush requests a sync. JSON serialization runs on the logging thread.
  - Only detailed mode writes memory samples and expensive timing fields to the log. Normal mode still takes one resource sample per written batch on the logging thread. The sample refreshes the crash report's resource snapshot and raises a `memory-pressure` warning when less than 16 MiB is available, at most once a minute.
  - In normal mode, a batch of routine activity is written 30 seconds after the last event, and at most 60 seconds after the first.
  - Warnings, errors and detailed mode keep a one-second quiet time and a five-second maximum.
  - Sleep, close, USB and power-off flush at once.
  - These targets hold while the writer is available; worker stalls, failed writes and power-loss durability have no such bound.
  - Normal allowed-wait events report operations lasting at least 50 ms, with their reason and duration. Detailed mode reports all measured waits.

- Known waits and reads marked with `AllowBlocking`.
  - The Android and desktop Library still reads book progress and prepares an opening on the main thread, also while a book is open. Its save timer queues the index on the profile writer. An explicit save or closing the Library waits for the write to finish.
  - On Android and desktop, the host checkpoint after a book opens waits on the main thread.
  - On Kobo, opening attempts only a native status update under the loading view, before input is enabled. It does not save or read back position, percentage or estimates, and it does not retry. Firmware 4.46.23836 and 6.0.279225 status-update disassembly leaves `DateLastRead` untouched. Full native progress writes remain at lifecycle boundaries.
  - KOSync sign-in and account settings wait for their write, so the caller can undo the change when the write fails.
  - Reader preferences, dictionary choices and bookmark and annotation sort changes do the same under `settings write`: each waits for its write, so no panel shows a save in progress and a failed write undoes exactly that change. A failed sort puts back the order on disk.
  - Annotation lists, the annotation editor and annotation export read saved rows on the main thread when the user opens them. Export destination writes run on a separate thread. Lifecycle handoffs wait for their completion.
  - The settings and annotation exceptions run when the user changes a setting or opens a panel, not on a page turn. The desktop and Android opening checkpoint can run while the user reads; it remains open work.

- Kobo reports a `wifi-off` violation when a KOSync sync that turned Wi-Fi on ends while the reader takes input. On firmware 4.46.23836, Nickel's `WirelessManager::off()` runs `killall dhcpcd` and waits for it on the main thread.
  - This happens at the end of a sync while reading or of a wake sync, at Skip, and at the end of an opening sync that outlasts the loading screen.
  - The event log records `main-thread-blocked` once and a `main-thread-wait` with the duration of each call. A Clara BW measured about 87 ms, and the wait stays reported.
  - When such a sync ends at sleep, at wake before the reader is shown or at close, the wait runs under the `wifi-off at sleep` or `wifi-off while closing` scope below.
  - The Wi-Fi power saver also turns Wi-Fi off through Nickel, under the `wifi-off before reader input` or `wifi-off at sleep` scope, so its wait is an exception and not a violation.
  - Both calls still record a `main-thread-wait` with their duration.
- The test executables check only work that runs inside event delivery, so a test can inspect saved data between events.

The reader also names these lifecycle scopes explicitly:

- `closing reader`: the reader is being destroyed and cannot accept input. Its destructor persists the informational KOSync timestamp and requests a diagnostic flush bounded to one second.
- `opening status before reader input`: the loading view still owns presentation. Nickel's interface-thread API attempts the status-only update once before the reader accepts input.
- `remembered layout before reader input`: the reader window is still being built. When the opened book's layout, margins or screen density differ from the last layout remembered in the shared settings, `reader-settings.json` is written, so the reader starts from settings that are on disk.
- `wifi-off before reader input`: the opened book is not presented yet. With the Wi-Fi power saver on, Nickel's `WirelessWorkflowManager::turnWifiOff()` waits for `killall dhcpcd` on firmware 4.46.23836, and for four child processes on firmware 6.0.279225, before the reader accepts input. Nickel offers no call that hands the whole shutdown to a worker.
- `wifi-off at sleep`: the reader is hidden for sleep, or wake has not shown it yet. The Wi-Fi power saver's `turnWifiOff()`, or `WirelessManager::off()` for Wi-Fi that a cancelled or finished KOSync sync turned on, waits for the same child processes.
- `wifi-off while closing`: the reader is closing and takes no input. `WirelessManager::off()` turns off Wi-Fi that a cancelled or finished KOSync sync turned on.
- `application quits`: Qt has ended the event loop, so no input can arrive. The engine interrupts idle layout at its next checkpoint and joins the worker. The shared profile waits for queued writes and closes. Mac and Android leave this way, and so does Nickel when it quits rather than powers off. `model.main-thread` quits an application while a screen still counts as taking input and checks that the close is not reported and the record survives.
- After a confirmed desktop reset, `desktop profile reset` allows the app to remove the profile after the event loop has ended and the reader window has closed.
- `final native progress before storage handoff`: On ordinary reader exit, USB handoff or shutdown, the reader stops accepting input and waits for its local checkpoint. Nickel's interface-thread API then saves native progress and finishes the reading session.

These scopes permit waits only at their lifecycle boundaries. They do not permit storage waits during reading. The opening status scope replaces the old native opening-progress write and its retries while reading.

- The native tests, the screenshot gallery and the timings run with `KOBALT_CHAPTER_MODE=0`, also set by `platforms/desktop/run-test.cmake`, so books open as Accurate whatever the Rendering preference says. A test that needs Fast calls `renderingMode::setOverride(1)`, and `KOBALT_CHAPTER_MODE=1` in the environment runs a whole suite as Fast.

- Native tests and Kobo report main-thread violations differently.
  - The native tests run with `KOBALT_STRICT_MAIN_THREAD=1`, set by `platforms/desktop/run-test.cmake`. A violation aborts the test and names the operation.
  - To list every violation with its call stack, run the tests with `KOBALT_STRICT_MAIN_THREAD=trace`, for example `KOBALT_STRICT_MAIN_THREAD=trace ctest --preset mac -R lifecycle --output-on-failure -V`. Trace mode logs each distinct stack once and lets the test continue.
  - On Kobo, a violation adds one `main-thread-blocked` event per operation to the event log. `model.main-thread` checks the guard itself.

- Diagnostic event writes run on their own thread. `flushDiagnostics()` waits for that worker and calls the main-thread guard; reader callers must be at a lifecycle boundary. Tests that read `events.jsonl` call it first.

## Focused Fast-engine checks

Build `kobalt-chapter-parity-tests` and `kobalt-fast-surfaces-tests` separately with `cmake --build build/desktop-mac --target <target>` from the repository root. Run each executable with `QT_QPA_PLATFORM=minimal:enable_fonts:freetype`. The parity program compares Accurate and Fast using the built-in Type Tester and link fixtures. It checks links, search and cancellation, saved lists, slice lookups, later-slice selection, reflow, reopening and book end. Percentage scrubbing is explicitly skipped in Fast. Focused desktop checks exercise its read-only Navigate indicator, chapter jumps and adjacent page previews. The fast-surfaces program checks estimated page labels and jump landings.

After building `kobalt-desktop-tests`, run `ctest --test-dir build/desktop-mac --output-on-failure -R '^desktop\.(fastSavedLists|fastBookEnd|fastProgressSurfaces|headerFooterChapterMode|settingsRendering)$'`. These checks exercise the reader controls and opt into Fast themselves. `settingsRendering` changes the mode in both directions without a new book-open event and checks position retention. These focused Mac checks do not establish Kobo compatibility, device latency or coverage of other books.

## Source checks

`platforms/checks/source-checks.cmake` searches the sources for patterns that caused regressions before. Each check compares its matches with an allowlist in `platforms/checks/`. A new match fails, and so does an allowlist entry that no longer matches, so the lists only change on purpose. A change to an allowlist is a decision for the user.

| Check | Allowlist | What fails |
| --- | --- | --- |
| Storage writes in interface code | `storage-io.allow` | `writeJson`, `QSaveFile`, `QSettings`, `QSql*`, `storage::checkpointProfile`, Qt file copy, rename or removal, recursive directory removal, `std::ofstream`, or a file opened for writing with Qt or a literal `fopen` mode in `src/app/` or `src/ui/`, outside a listed function |
| Blocking reasons | `blocking-reasons.allow` | An `AllowBlocking` scope in `src/` or `platforms/` with a reason that is not listed. Name a new reason in [Main-thread guard](#main-thread-guard) as well. |
| Forwarded blocking reasons | `blocking-forwarders.allow` | An `AllowBlocking` scope that takes its reason from a caller, outside a listed function |
| Reader names | `reader-properties.allow` | A `"reader_*"` string in `src/`, `platforms/` or `tests/` that is not listed with its meaning. Most are Qt properties, and a misspelled property reads as empty. |
| Short timers | `short-timers.allow` | A literal timer from 1 to 99 ms in `src/app/` or `src/ui/`, outside a listed function. 0 ms is allowed. |
| Reading headers below `reading/` | `reading-leaf.allow` | An include of a `reading/` header that is not listed, in `src/engine/`, `src/storage/`, `src/render/`, `src/platform/`, `src/ui/`, `src/publication/` or `src/support/`. These folders sit below `reading/`. List only headers with plain types that need nothing else from `reading/`. |

Run `cmake -P platforms/checks/source-checks.cmake` from the repository root, or `ctest --preset mac -R build.sourceChecks`, which also checks that planted matches and stale entries fail. The checks read source text. They do not follow calls through other functions, so a write that a helper hides is a matter for the [main-thread guard](#main-thread-guard).

## Page-turn diagnostics

Kobo builds can log input, render, display-flush and standby events that explain a delayed or doubled page turn. Verbose logging is opt-in at startup through `.adds/kobalt/diagnostics-enabled` or `KOBALT_DIAGNOSTICS=1`, and direct Kobo builds and diagnostic packages enable it automatically. [Page-turn diagnostics](validation/diagnostics.md#page-turn-diagnostics) describes the events and their limits, the Qt5 standby input guard and how to collect a report.

## Test inventory

| Group | Checks | Purpose |
| --- | --- | --- |
| Build compatibility | `cachePolicy`, `strings`, `sourceChecks` | Cache identity policy; sorted English string generation, UTF-8 and escape preservation, invalid input and missing literal UI-key rejection, and automatic rebuilds after copy changes; [source checks](#source-checks) |
| Fast model checks | `storage-assets`, `android-assets`, `profile-storage`, `record-writer`, `main-thread`, `reading-history`, `bookmark-store`, `highlight-store`, `annotation-database`, `appearance-settings`, `header-footer`, `resource-cache`, `reading-pace`, `reading-speed`, `engine-activity`, `local-resources`, `zip-resource`, `diagnostics`, `crash-reports`, `dictionary-store`, `image-damage`, `page-pixels`, `logical-word-counter`, `brightness-gesture`, `qt-compat`, `page-refresh-regions`, `screen-refresh`, `plain-archive`, `reading-progress`, `library`, `font-axes`, `touch-rotation` | Persistence, corrupt input, limits, recovery and portable state |
| Fast desktop checks | `startup`, `libraryOnboarding`, `reading`, `errors`, `storageDiagnostics`, `annotationTwoFingerTapConsumesWholeSequence`, `annotationRightClickRejectsChords` | Empty-library startup, picker cancellation, first-folder scanning, cover display, rendered pages, page turns, saved positions, opening failure, cancellation and engine diagnostic behavior |
| Engine integration | `vertical-spacing`, `source-index`, `location-round-trip`, `engine-contract`, `columns`, `advanced-text`, `alignment`, `indentation`, `page-layout`, `vertical-writing`, `mathml`, `line-breaking`, `fallback-styles`, `svg-limits`, `image-proportions`, `whitespace`, `links`, `search`, `word-selection`, `reader`, `publisher-markup`, `local-reader`, `document-word-count`, `document-cache` | CREngine, publisher markup, fonts, images, source positions, shared locations, the engine interface, logical counts and cached reopening |
| Session integration | `reading-book`, `bookmark-session`, `highlight-session`, `reader-session` | Worker lifetime, source leases, asynchronous results, persistence, appearance previews and recovery |
| Resource integration | `image-policy`, `resource-provider` | Image limits, cancellation, local HTTP serving, malformed requests and revoked resources |
| Desktop integration | `verticalJustification`, `features`, `diagnostics`, `stylesheet`, `bookmarks`, `bookmarkMerge`, `annotations`, `annotationModeFeedback`, `annotationDefaultView`, `annotationSelection`, `coordinateProbeSerialization`, `annotationGripMenus`, `annotationCrossPageDrag`, `annotationSectionBoundary`, `headerFooterDismissal`, `headerFooterChapterMode`, `headerFooterBookStatus`, `batteryPercentageOnly`, `selectionCrossPageDrag`, `annotationCrossPageOverlap`, `annotationOverlap`, `wordSelection.*`, `touchCursor`, `touchCursorOutsideReader`, `links`, `tappableLinks`, `bookmarkCornerLinks`, `settings`, `advancedText`, `globalLayout`, `columns`, `fullWidthPanels`, `dictionarySafeArea`, `dictionaryRedraw`, `dictionaryAppearance`, `dictionaryEditing`, `dictionaryBookSearch`, `dictionaryBookSearchUnicode`, `dictionaryDismissal`, `hardwarePageButtons.*`, `libraryPageButtons`, `opticalSize`, `desktopControls`, `navigation`, `largeInterfaceScale`, `largeInterfaceScaleLongExit`, `bookmarkReturn`, `booxMenuDismissalRefresh`, `library`, `libraryTextInheritance`, `libraryGridRows`, `libraryHold`, `libraryScanningCaption`, `libraryAtStart` | Real-widget interactions, handle-driven cross-page selection after explicit toolbar entry, including after dictionary dismissal, drag termination at page boundaries with held-pointer movement and fresh-grip continuation, grip adjustment through open selection menus, outside-tap dismissal and overlap rejection, persistence, error recovery, word-spacing reflow and persistence, typography popup footer separation, global margins and rotation across books and a fresh controller, per-book typography, fresh-book text inheritance and unread resets that preserve bookmarks and annotations, matching menu-heading typefaces, navigation, icon-only tabs, a tab bar that grows with its labels, taller option titles and an arrow-only exit for a caption that does not fit, with 150% interface text on a six-inch screen, the Library at the same text size after reading and after a failed opening, a Library scan caption that hides its progress squares when it does not fit beside them, native stdout/stderr and custom CSS reload |
| Reader lifecycle integration | `lifecycle.*` | Light panel navigation, preview drafts, failed apply and write recovery, closing during reflow, sleep/wake, orientation handoff, pending bookmarks, stale searches, search-highlight clearing after reflow, finish dialogs, progress conflicts, teardown filter removal, shutdown and USB position-conversion deadlines and required-save barriers, position and native saves that wait for quiet input or a standby request, complete saved/draft annotation frames and toolbar invalidation |
| Shared input and paint integration | `ui.*` | Touch cancellation, deleted targets/content, reentrant gestures, modal barriers, connected confirmation footers with adaptive stacking and patterned backdrops, standalone Library action button frames, fills and visible labels in normal, pressed and disabled states, icon-aligned overflow rows, consistent regular icon scaling at standard and Retina resolutions, and repaint restoration before nested host file pickers, transient annotation-mode feedback with a slashed off icon, mark ordering with creation times and multiline annotation rows, delete-cell alignment and item targeting after sorting mixed-height bookmark and annotation rows, compact menu dismissal damage with circular handle exclusions, progress/opening paint batching, header/footer isolation, combined chapter fields that preserve page counts, battery-percentage ink alignment in the status bar at 1× and 2× raster scales and across reading-strip sizes, fonts and densities, and annotation pixel/damage invariants |
| Portable platform integration | `reader-orientation`, `font-sources`, `system-fonts`, `nickel-dictionary-selection`, `nickel-reading-pace-cache`, `nickel-session-calls`, `nickel-session-volume`, `nickel-book-menu`, `nickel-font-scale`, `native-progress`, `native-sync-network`, `native-lifecycle`, `shutdown`, `usb-removal`, `page-transition-native`, `kobo-power-screen` | Library alternate-reader menu routing for direct, protected and remembered books, native disabled-action handling, manual orientation and lifecycle (sensor ownership and real debounce with `KOBALT_DESKTOP_SENSORS=ON`), source precedence and font-copy cleanup, dictionary identity, worker cancellation, fake session dispatch, current session-event progress and bookmark snapshots without changing persisted data, Cancel then unplug without a PLT hook, keeping Nickel's Large Print font scale out of Kobalt windows, then restoring it and restyling Nickel widgets changed meanwhile, progress blocking through USB processing, USB completion and refresh fallback policy; persisted Home backdrops, stale-book rejection, power-off status and native power-view lifetime |
| Representative literary corpus | `corpus.multilingual` | Arabic, Hebrew, Hindi and Japanese excerpts with native chapter titles, bundled script glyphs, page direction, search, selection, reflow and reopened source positions |
| Component integration | `ui`, `acknowledgments`, `kosync-ui` | Production control geometry, input, text, dictionary/footnote sheets and license paging |

- Model, engine, session, resource, lifecycle and component test names have the corresponding prefix, for example `session.reader-session`. Desktop checks have the `desktop.` prefix. The fast and integration lanes are disjoint; the full preset runs both. Use `ctest --preset mac -N` with optional label or name filters to list the current inventory.
- The paged annotation component check requests only visible excerpts, retains one visible batch, preserves compact appearance fields and disables actions on failed detail reads.
- The model checks use synthetic inputs and include no timed network-stall tests.
- Resource integration checks use local controlled servers, with no external service. The resource server accepts a host-owned native image decoder. Controlled decoders check reply lifetime, dimension-only requests, native effects, matching plaintext fallback, failed conversion and validated SVG sources. These checks do not exercise firmware image plugins.
- The standalone checks preserve the restored assertions from `develop`, with documented setup adaptations and additional regressions for discovered failures. They link existing portable core objects through one archive rather than compiling another application implementation. Desktop UI objects stay separate, so UI edits do not relink the portable standalone checks.
- Component checks link the existing UI objects. The restored component suite uses Fusion, matching the app.
- Test geometry documents share exactly the window's font inputs because CREngine uses one font manager per process. Their creation, queries and destruction run on the reader's engine worker to avoid concurrent access to CREngine's process-global state. The coordinate-probe regression holds a prior worker job and verifies that the probe waits behind it, uses the same worker and lets the GUI process the callback that releases the job.
- Page-tap helpers preserve the original pixel center and choose exposed paper when a panel covers it.

- Lifecycle checks use controlled host services.
  - The lifecycle executable preserves assertions from the selected methods in the former `tests/native-ui/reader_test.cpp` at `82b8935`. It links the existing production reader, session, book and canvas objects.
  - Controlled host services supply battery, rotation, progress and presentation callbacks. The public position codec runs natively; these tests do not load Nickel or check firmware symbols.
  - The new executable is a dependency of `mac-tests`, but not `mac-fast-tests`. Run `ctest --preset mac -L lifecycle` for this group.
  - Every registered case has a 120-second process guard and its own profile. Explicit behavioral timeouts remain unchanged.

- Lifecycle and preview fixtures use local books.
  - General lifecycle and preview checks use Type Tester.
  - Focused cover cases generate the original 128 × 64 cover with a large PNG text chunk, outside the first page.
  - Coverless and native-position cases use the original EPUB text and span IDs.
  - These fixtures are generated offline with the same deterministic ZIP writer as the desktop checks.
  - Sensor registrations, paused workers and publication resources are released after each case.

## Book fixtures

`tests/fixtures/cross-reader-progress-test.kepub.epub` is the unmodified synthetic KEPUB shared with [discussion #185](https://github.com/nicoverbruggen/kobalt/discussions/185) in the [reproduction gist](https://gist.github.com/babariviere/718d3b9e58f547670d673f7defa4b414). Its SHA-256 is `1dca19f0a6a31cf547e3785e82516ee7489134f194a1d3c78ab2f2c693a13e88`, checked by `engine.reader`. Keep its XHTML whitespace unchanged. The test reads the local fixture and runs no downloaded harness or script.

- The hyphenation fixture covers known difficult words.
  - The publisher-markup check also uses the unmodified TeX Users Group US English hyphenation exception list, `tests/fixtures/hyphenation/ushyphex.tex`, from [CTAN's hyphenex package](https://mirrors.ctan.org/info/digests/tugboat/hyphenex/ushyphex.tex). Its header permits use, modification and redistribution and retains the 2021 copyright notice.
  - SHA-256 is `9392bd6e14b2f34ebc31d2ba4eddb7d1266bf563bfd89c6161f63cfd7f00ef5c`.
  - The check verifies every permitted and forbidden break in all 1,753 words against the compiled engine, after applying US English's two-letter prefix and three-letter suffix limits.
  - This is a corpus of known difficult words, not a representative measure of general English hyphenation quality. The test needs no download.

- Type Tester is the general reading and screenshot fixture.
  - General desktop reading checks, diagnostics, feature interactions and screenshots use `tests/fixtures/trevelyans-type-tester.kepub.epub`. This is [Trevelyan's Type Tester v1.2](https://github.com/nicoverbruggen/type-tester-epub/releases/tag/v1.2), a public-domain typography test book.
  - The fixture includes a CSS correction to keep each chapter label and its following title together: `h2.chapter-num` has `break-after: avoid`, and `h2.chapter-num + h1` has `break-before: avoid`, with their `page-break-*` equivalents. Only `OEBPS/styles.css` differs from the upstream KEPUB's contents.
  - The SHA-256 checksum is `1050bc7af6a6b19267319c8b56965ca7cbf63abedfa8079ab5c4eacbb6c407ac`; CMake verifies it before building the desktop checks.

The book is checked in, so testing needs no download or another checkout. Screenshots include the book's cover and narrative text. Synthetic books remain for focused session, malformed-input and stylesheet regressions where controlled content is necessary. Passing this real-book check does not replace a broader publication corpus.

- Amstelvar Alpha is the variable-font fixture.
  - The optical-size and engine reader checks also use `tests/fixtures/AmstelvarAlpha-VF.ttf` from [Google Fonts revision c62e1a5](https://github.com/google/fonts/tree/c62e1a5a52eb5dc1d2fdf7cea8d4fa859c40180f/ofl/amstelvaralpha). Its SIL Open Font License is stored beside it in `AmstelvarAlpha-OFL.txt`.
  - The unmodified 128,312-byte font has SHA-256 `8064db0a8d839ae41296252291acb8e4deffab64dddfb55485b0180420568626`, verified by CMake.
  - The desktop test copies it into its isolated profile, selects it through the real picker, changes optical size without changing text size and reopens the book to check persistence.
  - The engine test checks real weight-axis rendering, independent thickness, optical size, saved settings and invalid values with the same font.

The full screenshot gallery also uses the international chapters, the Gutenberg editions and the performance books documented in [Screenshots and gallery](validation/gallery.md).

## Profile fixtures

`tests/fixtures/profiles/v1.0-beta.N/` holds the Kobo profile of each released beta, as `.adds/kobalt` holds it after reading the Type Tester. Each profile has the reading position, a text size one step above the default and a bookmark. Betas that support highlights also have the highlight "into". The folders contain only profile files and the root files a device keeps there, such as `config.json`, `uninstall` and `.initialized`. They contain no package, logs or caches. `profiles.json` records the expected values for each beta.

- Betas 9 and 10 are real profiles. The official release ran in VirtualNickel on a Clara BW with firmware 4, and the profile was copied after the session.
- Betas 1 to 8 were made by a small program compiled against that tag's own storage code. It calls the tag's own save functions with the Kobo paths and options of that release. Values that only the engine produces, such as page counts and `dom_version`, come from a VirtualNickel run of the same release. The file names, keys and database schema match those runs. The databases use SQLite's 4096-byte default page size, while the Kobo packages wrote 1024-byte pages. No check depends on the page size.
- `model.legacy-profiles` opens each profile with the current storage code: profile preparation without reset, readable settings, the current database schema, and the same position, text size, bookmarks and highlights.
- `kobo.profile-migration` runs each profile through the Kobo update worker and checks that every profile file reaches `userdata/` unchanged, that the rest stays at the root and that the cleanup moves the originals into `userdata/backups/legacy-profile/`.

When a beta is released, add its profile from a VirtualNickel run of the official package, and add its values to `profiles.json`. Never edit an existing profile to make a check pass.

## Temporary files and timing

Shared native fixtures verify their immutable staged asset bundle once when constructing reading-font inputs. Model matrices reuse those paths without retaining font bytes or open files. Desktop rows also reuse the placeholder font registration, while each profile supplies its own optional sideload directory. Asset mutation and recovery checks use separate bundles and retain production verification on every requested check.

- Native checks and screenshot runs use private temporary directories.
  - All native checks and screenshot runs use private working and temporary directories under `build/desktop-mac/test-tmp/`.
  - The CMake parent removes those directories after success, failure, signal termination or its timeout: 30 seconds for fast checks, 120 seconds for integration checks and 300 seconds for the full screenshot run.
  - Regression children have a 90-second guard. CTest leaves five seconds after the launcher guard for cleanup. These process budgets detect hangs; they do not change per-action assertions or USB deadlines.
  - Desktop fixtures drain the reader before removing their profiles.
  - Screenshot staging stays inside the parent-owned temporary directory. If replacing a complete screenshot set fails and rollback also fails, the previous set remains outside that directory and the error names its location.
  - Keep the current screenshot set, latest useful failure evidence and incremental caches.

Timing method and measurements are in [Performance and evaluation](validation/evaluation.md).

## Feature coverage and limits

| App feature | Current evidence | Remaining limits |
| --- | --- | --- |
| Startup, opening and closing | Desktop startup, reading and errors; reader-session invalid archive, unavailable resources, source replacement and shutdown cases | Native file dialogs, Finder handoff and drag/drop are not automated |
| Rendering and typography | Engine layout, alignment, indentation, line breaking, whitespace, fallback styles, vertical text and MathML; publisher fonts and generic families, IDPF/Adobe font obfuscation, Kobo style removal, Bionic rendering and selection, image scaling, transparent colour and dark mode with near-neutral text and preserved inline and block background contrast, real variable axes and saved typography; desktop font/size interaction | Finite synthetic inputs do not cover every publication, script or font; the broader multilingual corpus is not restored |
| Navigation and reading state | Desktop page turns, chapter selection, search selection and reopen; reader-session turns, rotation, source anchors and non-linear sections | Physical buttons and device rotation sensors need platform validation |
| Search | Original Unicode, combining text, inline markup, soft hyphen, page/chapter boundary, context spacing and duplicate-result assertions; real-widget search/selection; session cancellation and reflow | Broader real-publication and language corpora remain finite |
| Links, footnotes and word selection | Original link classification, decoration, note boundaries/limits, hidden notes and exact-return assertions; Unicode/punctuation/word geometry and cross-page selection; real-canvas footnote opening, passage navigation/return and website cancellation | No external browser is launched by the native suite |
| Bookmarks | Store/session corruption, failed writes, merging, reflow and immediate first add; desktop add/list, removal cancel/confirm/reopen, and automatic merge after an actual typography change | Broader combinations of imported annotations and publication changes remain finite |
| Highlights and annotations | Store/session persistence, ranges, overlap rejection and failure cases, saved-highlight editing in annotation mode and word lookup on saved text outside it and draft/edit handle moves blocked across saved passages; real-canvas word highlighting, draggable draft endpoints, long-press selection with immediate single-word lookup, word selection within links with a direct two-row action popover instead of automatic lookup, and direct link dispatch from Follow link in the regular selection popover without the retired action menu and its absence from the marking popover, word and phrase lookup with adjustment handles and no annotation menu actions, selection clearing on dictionary dismissal, explicit annotation-mode entry before selection expansion, handle expansion, ordinary page taps and swipes, word-edge resistance and Native line-end handle expansion, paper-colored Color, Style and Actions sections, color-first choices with vertically centered swatches and labels, connected fine-grid heading borders, checked style cells without solid selection fills, no Dismiss action, and style/action groups on grayscale displays, independent color/style choices with explicit save/apply, color-preserving underlines, remembered styles, outside-tap dismissal without page actions, clearing normal word selections while preserving annotation-mode drafts, repeated selection taps without clipped cards, grayscale shaded/solid/dotted style selection, the checked menu toggle with no instruction banner, immediate menu dismissal on both mode changes and a nonblocking indicator that dismisses itself, long press on exposed text to close the menu and select or drag without lifting, mode-toggle exit without reflow, and connected style/action cells with padded actions and full labels beneath their icons at Native and 300 DPI, blocked-write error/retry and removal cancel/confirm; two-finger sequence consumption and right-click chord rejection | Physical touch hardware and every overlapping input sequence require separate validation |
| Settings, appearance and chrome | Appearance/header-footer models, session previews, real font/size/thickness/spacing/alignment/hyphenation/margin/preset application, settings draft/apply, persistence, restore cancellation, failed preview/apply recovery, drafts through sleep and shutdown, and write-error retry | Some individual controls and font-axis combinations are covered through state/component logic rather than every UI permutation |
| Progress, statistics and pace | Reading pace/speed, logical word counting, document/chapter totals with hidden text, Unicode and duplicate anchors, cancellation and retry, persisted counts after reflow/reopening, progress conversion and ReadingBook persistence and platform-service stubs; statistics screenshot; Activity summaries, hiding and deleting a book's activity, and the Activity screens | External reading-session services are tested separately |
| Dictionaries | Controlled network replies, archive checksums and limits, installation, lookup, cancellation and removal, including an exact multiword StarDict entry, folder dictionaries beside a native provider, per-book selection, missing folders, cancelled preparation, missing derived indexes, valid replacements, invalid replacements and opening-worker rejection on cold and retained opens; dictionary dismissal through X and outside taps in both themes, unchanged reading position, cleared normal selection and one full-refresh request; dictionary cleanup while its reader is hidden; default definitions and previews following the resolved book font, explicit font overrides preserved across book-font changes, font and size choices with previews, draft apply and persistence across reopening, definition pagination and automatic leading at larger sizes, unclipped serif and sans-serif size previews; desktop settings screenshots | No live public download or optional real-dictionary archive is required by these tests |
| About, licenses and desktop controls | Original embedded-license, paging, wrap, monospace and clipping assertions; production button/slider/choice/paging components; real resolution/rotation/toolbar/page-button actions and About screenshots; font registration retries, optical-axis bounds and real optical-size selection/persistence | Native file choosers and OS font discovery are not automated; the variable-font corpus is limited to one fixture |
| Resources, errors and recovery | ZIP/local resource/cache checks, plain archives, resource-server protocol and image-policy checks; reader-session changed/revoked sources, cancellation, stale callbacks, pending images and retained reopening; diagnostic checks | External storage removal and real network/device conditions need platform validation |
| Custom book CSS | Desktop stylesheet pixels; engine preview inheritance at both densities and themes; local reader verifies retained/disk cache invalidation after CSS changes, removal, maximum-size, oversized, NUL-containing, unreadable and malformed CSS | The full supported CSS cascade is not exhaustively tested |
| Sleep, USB, light, e-ink refresh and Nickel lifecycle | Real reader sleep/wake and orientation handoff, opt-in sleep images, sleep screen styles and charging updates, preserved clock-free snapshots, sleep-image handling at close and USB, bounded persisted images and last-book selection, active-reader input guards, finish dialogs and progress conflicts; USB takeover of pending saves, active export exclusion and shutdown save outcomes; portable brightness, refresh-policy and damage checks | Host callbacks are controlled substitutes. These native checks do not establish hardware behavior or firmware compatibility |
| Packaging and installation | Assets are verified and staged by the platform build projects | This native suite does not validate installation packages or physical firmware compatibility |

Passing tests are evidence for the listed cases. The table records gaps so that they are not mistaken for guarantees. Public firmware symbol/interface checks are deferred pending a separate decision about the approach. This public validation path has no private runtime dependency.

Basic missing-file, cancel/open and reopen checks already run through the actual desktop controller; their old test-host copies are not restored. The old scroll-only test canvas is replaced by the production graphics canvas. Other frontlight-specific navigation rows remain with platform adapter work. The selected paint-region, annotation-frame, font-source, orientation and literary checks now run in the groups above. Broader platform and corpus coverage remains deferred.

Deliberately excluded: duplicate opening/reopening workflows, the retired scroll-only canvas and Python tooling tests, exhaustive cosmetic permutations, and the word-count benchmark. Linux framebuffer animation submission, remaining Nickel adapter behavior, Android/BOOX-specific checks and broader multilingual behavioral assertions remain separate work. No Mac SDK shims are added for Linux framebuffer APIs. Public firmware compatibility checks remain deferred.
