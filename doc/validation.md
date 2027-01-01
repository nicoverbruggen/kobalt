# Native validation

Use a prepared native Qt 6.11 or newer Qt 6 SDK. Configure once as described in [Building](building.md). The examples below use Mac; Linux has corresponding `linux` presets. Desktop defaults to sensorless orientation. Enable `KOBALT_DESKTOP_SENSORS` for sensor lock/debounce and borrowed-sensor handoff checks; the default suite retains manual rotation and sensorless lifecycle assertions. Run the commands below from the repository root. They use this checkout's code, assets and incremental cache. No device, firmware, Python or private service is required.

This file holds the everyday commands, the guards, the test groups, the book fixtures and the feature coverage with its gaps. The detail for each feature area is in its own file under `doc/validation/`, listed in [Area checks](#area-checks).

## Everyday commands

| Task | Build | Run or output |
| --- | --- | --- |
| Light app checks | `cmake --build --preset mac-light-tests` | `ctest --preset mac-light` |
| Light gallery | `cmake --build --preset mac-light-screenshots` | `build/screenshots/mac-light/index.html`, relative to the repository root |
| Fast checks | `cmake --build --preset mac-fast-tests` | `ctest --preset mac-fast` |
| All native checks | `cmake --build --preset mac-tests` | `ctest --preset mac`, or `cmake -DPRESET=mac -P cmake/validation-record.cmake` to build, run and [record](#validation-guard) the pass |
| Integration checks | `cmake --build --preset mac-tests` | `ctest --preset mac-integration` |
| Screenshot gallery | `cmake --build --preset mac-screenshots` | `build/screenshots/mac/index.html`, relative to the repository root |
| Interactive app | `cmake --build --preset mac` | Open `build/desktop-mac/Kobalt.app` manually |
| Native, paired Linux and Kobo checks on Mac | none | `bash tools/ci/validate.sh` from the repository root; see [Parallel validation](#parallel-validation) |

- Use the light lane for routine UI changes.
  - It checks startup, opening and paging, saved reading position, error handling, storage diagnostics and gallery integrity.
  - Its primary-view tour checks Library, reading, chapters, statistics, text and font controls, layout, settings, bookmarking, search and saving an annotation in both themes and reader sizes. The light gallery captures that tour without downloading books.
  - It does not replace lifecycle, migration, corpus, platform or full feature checks.
  - Before a beta release, run all native checks with `KOBALT_TEST_ALL_VARIANTS=1` and the full gallery, followed by the required platform validation.

Gallery workers, scene filters and their limits are described in [Screenshots and gallery](validation/gallery.md).

### Mac test coverage

The optional `mac-coverage` preset instruments desktop code and tests with Clang. It uses the normal dependency cache and leaves the external engine build unchanged. From the repository root, select the same [Mac SDK](building.md#mac) as the regular build:

```sh
cmake --preset mac-coverage -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"
cmake --build --preset mac-coverage
ctest --preset mac-coverage
```

Each process writes its own profile under the coverage build directory. Start with an empty `profiles/` directory for a fresh measurement. Merge the profiles and select the executables that exercise the code of interest. For example:

```sh
build=build/desktop-mac-coverage
xcrun llvm-profdata merge -sparse "$build/profiles" -o "$build/all.profdata"
xcrun llvm-cov report -instr-profile="$build/all.profdata" "$build/kobalt-startup-recovery-tests" -object "$build/kobalt-native-startup-wait-tests"
```

Use `llvm-cov show` with the same arguments to see individual lines. Check device-only paths with the corresponding platform tests.

### Desktop memory checks

Use the sanitizer presets for bug fixing and regression testing. The suite covers startup, desktop window destruction after a failed open, reading, the opening logo, the reader lifecycle and desktop annotation tests. Highlight and reader session tests run in both Accurate and Hybrid modes. It also runs `engine.epub-compatibility`, `engine.image-proportions` and `engine.document-cache`, which hold cases that only an instrumented engine reports: reads after a malformed GIF, a division by a zero image side and a use after free in the name tables. The tests run headlessly with local fixtures and temporary profiles.

- AddressSanitizer detects invalid memory accesses in the paths the tests execute. Its allocator made the uninitialized opening label fail consistently in the regression case. It does not detect every uninitialized read.
- UndefinedBehaviorSanitizer's `vptr` check detects operations on C++ objects whose type or lifetime is invalid.
- A report from either tool fails the test. The presets instrument Kobalt's desktop code, the tests and the Blaze engine.
- The engine is a separate build, so `dependencies/local-engine.cmake` adds the address and division checks to its flags when `KOBALT_SANITIZE` is on. It has no `vptr` check.
- The presets reuse the prepared Qt SDK and dependency libraries, which stay unchecked.
- On macOS, a test that starts a child process through `QProcess` can fail with "Process crashed" in a sanitizer build. `QProcess` forks. If another thread holds an AddressSanitizer lock at that moment, the child gets a copy of the held lock, and a macOS after-fork handler stops the child before it starts the program. The EPUB fixture writer in `tests/support/book_fixtures.h` starts `zip` with `posix_spawn` for this reason. The other tests that use `QProcess` start few processes, so this failure is rare for them.

Save the failing test name and the first Kobalt stack frame. Fix the cause and rerun the same test, followed by the affected suite. Use the ordinary build for timings. Before testing a Kobo startup change on a physical device, exercise the target package on matching firmware in a disposable test environment.

#### Mac

Run these commands from the repository root. Select the same Qt SDK as the regular Mac build.

```sh
cmake --preset mac-sanitize -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"
cmake --build --preset mac-sanitize
ctest --preset mac-sanitize
```

For an individual reader UI or lifecycle case, use `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ctest --test-dir build/desktop-mac-sanitize -R '<test name>' --output-on-failure`.

Apple Clang's AddressSanitizer on this Mac does not include LeakSanitizer. To inspect the opening test separately, build `kobalt-reader-ui-tests` in the regular Mac Debug build and run it under the macOS leak checker:

```sh
QT_QPA_PLATFORM=minimal:enable_fonts:freetype QT_STYLE_OVERRIDE=Fusion \
  TMPDIR="$PWD/build/desktop-mac/test-tmp" \
  leaks --atExit -- build/desktop-mac/kobalt-reader-ui-tests openingLogoSplash
```

Read the test result and the leak summary. Zero reported leaks describes that process at exit. The tool can report limits on the memory it could inspect.

#### Linux and CI

Run from the repository root to use the pinned kobuild Linux image:

```sh
KOBALT_NATIVE_SANITIZE=1 bash tools/ci/native-tests.sh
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

## PocketBook

See [PocketBook validation](validation/pocketbook.md) for per-model firmware results, package checksums, stock-reader handoff tests and the physical Era Lite checklist.

## Kindle

- Use the [Kindle build commands](building.md#kindle) for native headless testing and stock-runtime package verification.
  - Native checks exercise the application reader with fresh and migrated profiles, touch handling, page buttons after wake, display refresh requests and launcher recovery with simulated services. The rescan check adds a second EPUB to a temporary Library, reads it and checks progress in both books. The search check inspects the rendered excerpt on the Kindle canvas because a blank result can still accept taps.
  - The fake display driver uses the production submission and completion path for MediaTek, Rex and Zelda. It checks busy submissions, failed waits, the firmware's silent timeout boundary and the positive completion results returned by Rex and Zelda. The Wario test checks the request fields, alignment and ioctl value.
  - The independent ABI fixture records facts from a checksum-pinned KOReader declaration: structure offsets, ioctl values, waveform numbers and swipe flags.
  - It is a static contract comparison, not a captured KOReader execution or a comparison of refresh policy.
  - Kobalt uses AUTO for ordinary grayscale partial updates. On Colorsoft the tests cover RGBX and BGRX byte order, inversion, stride padding, and the GCC16 and GLRC16 requests for painting or clearing color.

- Kindle dictionary tests import an installed dictionary, check language selection and legacy ORDT2 headword lookup, and clean up obsolete indexes and unsupported-file markers. The launcher waits up to five seconds for indexing before proceeding. A slower import can finish while the reader is open. Exiting the reader stops any remaining importer before USB resumes. The launcher checks USB recovery after an interrupted import and rechecks stock Home before taking over the screen.
- The Kindle OTA test accepts a local ZIP with one action and checks that the host gets one restart request. It also checks deferred exit on older launchers. It stages both ABIs and invokes the packaged selector code in the headless reader. It checks rollback after a failed trial, confirmation, profile preservation and rejection of missing helpers. The launcher test checks preflight and slot validation before any stock service changes. It also checks that only a compatible launcher and supervisor enable downloads. The scriptlet test checks a restart with USB held, a failed preflight, a crash before confirmation and refusal to downgrade or restart repeatedly after confirmation. The native reader tests show the host update dialog during sleep and check that it blocks page keys after wake. The Library success notice waits for a known awake state but does not wait for a slow battery query. Check USB export and Home recovery during an update on each supported ABI before rollout.
- For a local [Kindle update trial](building.md#kindle), use two full packages and a disposable copy of a profile from the starting build or earlier. Run the server with `--fault truncate`. Choose **Update Now** while reading. Check that the download fails, the book stays open and the next launch uses the original build. Repeat with `--fault corrupt`.
- Restart the server without a fault. Turn a page, then choose **Update Now** once. Watch the download progress and the verification and unpacking messages. After the restart, check that **Update successful** shows the installed version. Choose **Continue reading**. Repeat from the Library and check that the button says **Continue**. Check that the message does not appear on the next launch or after a rollback. Check the build in About, the passage on screen and the saved bookmarks and highlights. Close Kobalt and start it again. The new build must stay active without a second restart. Repeat with a fresh copy of the starting installation and its matching profile. A ZIP request in the server log only shows that the download started.
- Archive checks exercise package generation without an SDK, including both runtime directories, matching build identities and shared assets, profile and build-cache exclusion, checksum regeneration, missing files, symlinks and failed generation preserving the previous ZIP. ZIP metadata can vary between runs; these checks do not establish byte-for-byte reproducible archives.
- Model checks map the supported model codes to display family and density, and reject unlisted devices before stock services are stopped. The launcher test checks runtime selection when both loaders exist. Missing or incompatible loaders and failed device preflight leave stock services running. The tests cover recovery with Home in memory and with Home stopped. They check that Kobalt resumes the window manager only when it paused it, releases the launch lock after a failed repaint and keeps it while the reader runs or a service remains paused.
- On Oasis 3 firmware 5.14.2, restarting the framework grants group access to directories under `/var/tmp`. Cool Reader rejects that change to `qtembedded-0-0`. To verify recovery, open and close Cool Reader first, then exit Kobalt after a framework stop. Wait for Home and open Cool Reader again without rebooting. The same directory should retain its original private mode.
- Package verification runs the ARM application against stock PW5 libraries for hard-float or PW3 libraries for soft-float through QEMU userspace. It uses an offscreen Qt plugin and does not exercise the real Kindle QPA or a firmware kernel.

To independently recheck the ABI fixture, download the [pinned KOReader declaration](https://raw.githubusercontent.com/koreader/koreader-base/43c2e1c4c29f8b6caa95d1a0996cc2b55fc682ed/ffi/mxcfb_kindle_h.lua) into `build/kindle-abi/mxcfb.lua`, then run `cmake -DBUILD="$PWD/build/kindle-abi" -DHEADER="$PWD/build/kindle-abi/mxcfb.lua" -P cmake/kindle/compare-abi.cmake` from the root. The script verifies its checksum, compiles its C declarations with a host compiler, and checks the constants and offsets against the fixture. It also reports the legacy, Rex, Zelda and MTK structure sizes. This check does not download dependencies or run firmware.

Verify touch, panel refresh, sleep and wake, and return to the stock interface on physical hardware. USB transfer and standby power also require physical checks.

## Parallel validation

On a Mac, `bash tools/ci/validate.sh` runs `mac`, `linux-extra` and `kobo`. The `mac` lane records the full native suite. The `linux-extra` lane builds the Linux tests in the pinned image and runs the host, storage, engine and timing checks selected in `tests/areas.cmake`. The `kobo` lane builds with the [native SDK](building.md#native-sdk) by default and runs both sets of ARM tests with QEMU. A container can provide QEMU without compiling the reader. To skip the SDKs, use `bash tools/ci/validate.sh mac linux-extra`.

The paired run enables all data variants on both systems. It compares the full CTest inventories in `build/validate/` after both lanes pass. Test names, commands, arguments and properties must match after accounting for the build and tool paths. Linux must also run `platform.screensaver-loader`, `platform.pocketbook-instance-lock` and `lifecycle.usbStorageLifetime`. These tests use Linux system calls. If a registration differs, check both inventories. A shared registration can still exercise different code on each system. Include tests of platform-specific paths in the Linux selection.

Use `bash tools/ci/validate.sh mac linux` for both full suites, or `bash tools/ci/validate.sh linux` for Linux alone. Linux hosts default to `linux` and `kobo`. CI keeps its full Linux suite and sharding. Each lane writes its log to `build/validate/<lane>.log`. The run fails if a lane or the comparison fails.

- With 10 or more cores, the lanes run at the same time. The Linux and Kobo lanes each get about a quarter of the cores, at least two and no more than the container engine has. The `kobo` lane passes its share as `JOBS` and `KOBALT_DOCKER_CPUS`. The `linux` lane passes it as `JOBS` only, which limits its compile and test jobs but not its container. The `mac` lane keeps the settings of its presets.
- With fewer cores, the lanes run one after another with their usual settings.
- `KOBALT_VALIDATE_PARALLEL=0` or `1` forces the choice. `KOBALT_VALIDATE_CPUS` sets the core count. An explicit `JOBS` or `KOBALT_DOCKER_CPUS` applies to the Linux and Kobo lanes.
- The run registers with the evaluation lock for its whole length ([Machine load](release-evaluation.md#machine-load)). Performance comparisons need an idle machine, so an evaluation waits for the run, and the run waits for an evaluation. The Kobo builds of the run do not register again.
- Stopping the run, for example with Ctrl-C, stops every lane and cleans up its temporary containers.
- In a worktree without a desktop build, the `mac` lane configures one first. It finds Qt through `CMAKE_PREFIX_PATH`.
- It does not build packages or run device checks.

## Area checks

Each test has one area label in addition to its group and lane labels. An area run is the short loop while you work on one feature. Build `mac-tests`, then run `ctest --preset mac -L <area>` from the repository root. `ctest --preset mac -N -L <area>` lists the tests of the area. `-L` takes a regular expression. No area label contains another label, so the plain name selects only its area.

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

Run `cmake -P tests/build/validation-areas.cmake` to compare this table, the labels and their CTest filters under each area heading with `tests/areas.cmake`. CI runs this check even when only documentation changes. Device guides without a CTest area do not need a label.

- Register and document a new test.
  - Configuration fails when a test has no area. `kobalt_test_areas` in `tests/areas.cmake` maps test names to areas; the first matching pattern gives the area.
  - Add a new test to that list.
  - Put a one-line comment above its test function, or above `main` for a whole-executable test, that says what it checks.
  - The area file keeps an area summary and the facts that the test code does not show: limits and gaps, environment variables and capture switches, diagnostics, firmware notes and rationale. Do not list each assertion there.

## Validation guard

The full native suite, the full gallery and Kobo packages take minutes. `cmake/validation-record.cmake` checks for compatible evidence before running native tests and tracks completed galleries and Kobo packages.

To run the full native suite and record a pass, run this from the repository root:

```sh
cmake -DPRESET=mac -P cmake/validation-record.cmake
```

- On a new tree the command builds `mac-tests`, runs `ctest --preset mac` and records the outcome. It exits with the status of the step that failed.
  - Use `-DPRESET=linux` on Linux.
  - Add `-DARGS="-L;model"` to run and record that selection instead.
  - `-DJUNIT=<file>` also writes a JUnit report.
  - A plain `ctest --preset mac` run is not recorded, because CTest has no step that runs after its results are known.
  - The launcher's full-suite action and the release profile of [Release evaluation](release-evaluation.md) run the full suite through this command, so their passes count.
- The full `screenshots` target records itself when a complete capture finishes.
  - Captures filtered with `KOBALT_GALLERY_SCENE` or `KOBALT_GALLERY_CASE` are not recorded.
- `cmake/kobo/build.sh` records each package with its target, native or container build, logging choice, source identity, resolved version, OTA URL hash and ZIP checksum. The launcher holds the target's output lock through recording. The guard checks the current ZIP before it reuses a record.
  - `--check` builds are not recorded.

- A record contains the run, its options, a tree hash and the time.
- Native passes are specific to their variant mode.
  - Native records distinguish `variants=representative` (the default) from `variants=all` (`KOBALT_TEST_ALL_VARIANTS=1`). Both records can exist for the same tree.
  - A representative pass does not satisfy an all-variant check or block its run.
  - Native runs live under `build/validation/native/`. The first row of `run.tsv` identifies the revision, source tree, selection, variant coverage, default chapter mode, build cache, CTest configuration and runtime settings. The next row records time, enforcement, CTest exit status, the number of selected tests and the JUnit checksum.
  - Each test row records its name, functional result, effective chapter mode, observed check, violation count and report checksum. The per-test files list the operations. `functional` covers checks outside the native wrapper. `unlinked` identifies executables without the main-thread guard. A missing report or skipped test leaves coverage unverified.
  - `KOBALT_STRICT_MAIN_THREAD=1` is the default. A live violation aborts the process. Both `trace` and `0` continue and record violations. The wrapper reports these even when CTest succeeds.
  - With the same inputs, a strict request evaluates the recorded violations without rerunning clean tests. A recorded violation fails strict evaluation. A functional failure remains a failure under every policy. Only incomplete checks need to run again. A relaxed request reruns tests interrupted by a strict guard abort with the original execution options. Set `KOBALT_REVALIDATE=1` for a deliberate fresh run, for example after fixing an external failure.
  - The JUnit report includes reused tests after a partial retry. The per-test files retain the enforcement used for each original check.
  - The guard distinguishes runtime options such as `KOBALT_ANNOTATIONS_SQLITE` and `KOBALT_PAGE_SPLITTER_EXPECT`, including inline assignments. Mutable test lists, repeated runs and external book overrides require fresh evidence. An exported revision uses its own files and source information.
  - A legacy native pass line does not establish coverage.
- The tree hash covers tracked files and untracked files that Git does not ignore.
  - It leaves out `doc/`, all other Markdown files, `.claude/` and `build/`.
  - The same content gives the same hash whether it is committed, staged or only in the working tree.
  - If a file changes while the run is in progress, the run is not recorded.
- Records stay in `build/validation/` of the worktree that ran.

- Check whether the current tree passed with `cmake -DMODE=check -DRUN=ctest:mac -P cmake/validation-record.cmake`. To check a selection, pass the same `-DARGS` as the original run.
  - Prefix that command with `KOBALT_TEST_ALL_VARIANTS=1` to check release coverage.
  - Other run names are `gallery:mac`, `kobo:qt5` and the other Kobo targets.
  - `-DMODE=hash` prints the tree hash.

- The optional local Claude Code hook can call `cmake -DMODE=hook -P cmake/validation-record.cmake` before each Bash command.
  - Keep its configuration in the ignored `.claude/` directory; the repository does not install the hook.
  - It refuses a full `ctest --preset mac` or `linux`, the recording command above, a full gallery build and a Kobo package build when the record shows that this tree already passed. Its message names focused label runs instead.
  - To run one anyway, put `KOBALT_REVALIDATE=1` before the command.
  - Runs with `-L`, `-R`, `-E`, `-N` or another test selection, filtered galleries, `--check` builds and the launcher's own tests always proceed.
  - The hook allows a command that it cannot read with certainty, and a run whose output directory is missing.

## Main-thread guard

`src/support/main_thread.h` enforces the rule that a page turn never waits for storage. The reader registers as interactive while a tap can turn the page. A storage write or wait on another thread violates the guard when it runs on the main thread during that time, unless an `AllowBlocking` scope names a reason. Sleep and host checkpoints use such scopes.

- Guarded operations report themselves. They include profile database calls, synchronous record writes and flushes, JSON, bookmark, highlight, sleep-snapshot, dictionary and annotation-export files, and Nickel progress and reading-time writes on Kobo.
- Diagnostic timing and durability follow the event type.
  - The logging worker serializes events and writes them in batches. Warnings, errors and lifecycle flushes request a storage sync.
  - During a foreground book opening, the worker syncs each pending batch within one second of its first event, even with input. First page paint, cancellation or failure requests an immediate sync of the remaining events. The caller never waits for this sync. Background preloads do not start this policy.
  - Only detailed mode writes memory samples and expensive timing fields to the log. Normal mode still takes one resource sample per written batch on the logging thread. The sample refreshes the crash report's resource snapshot and raises a `memory-pressure` warning when less than 16 MiB is available, at most once a minute.
  - Outside opening, the worker writes routine activity in normal mode without a sync. It waits 30 seconds from the first event or the most recent input, whichever is later, up to 60 seconds from the first event.
  - Warnings, errors and detailed mode keep a one-second quiet time and a five-second maximum.
  - Sleep, close, USB and power-off flush at once.
  - These targets hold while the writer is available; worker stalls, failed writes and power-loss durability have no such bound.
  - Normal allowed-wait events report operations lasting at least 50 ms, with their reason and duration. Detailed mode reports all measured waits.

- Known waits and reads marked with `AllowBlocking`.
  - The Android and desktop Library still reads book progress and prepares an opening on the main thread, also while a book is open. Adding a book also writes its Library thumbnail on the main thread. Its save timer queues the index on the profile writer. An explicit save or closing the Library waits for the write to finish.
  - The reader queues the opening checkpoint after first paint. The host must not repeat it synchronously.
  - On Kobo, opening attempts only a native status update under the loading view, before input is enabled. It does not save or read back position, percentage or estimates, and it does not retry. Firmware 4.46.23836 and 6.0.279225 status-update disassembly leaves `DateLastRead` untouched. Full native progress writes remain at lifecycle boundaries.
  - KOSync sign-in and account settings wait for their write, so the caller can undo the change when the write fails.
  - Settings queues a changed draft on the profile writer. The reader applies it after the GUI receives confirmation. A failed save keeps the draft open for retry, or drops it with Discard changes. Discard writes nothing.
  - Individual preferences, including list sort order, take effect in memory. Settings includes confirmed edits in its draft. Outside Settings the profile writer saves changes in the background. A failure keeps the latest changes for retry.
  - The per-book dictionary choice still waits under `settings write`. A failed write undoes that choice.
  - Annotation lists, the annotation editor and annotation export read saved rows on the main thread when the user opens them. Export destination writes run on a separate thread. Lifecycle handoffs wait for their completion.
  - The settings and annotation exceptions run when the user changes a setting or opens a panel.

- Kobo reports a `wifi-off` violation when a KOSync sync that turned Wi-Fi on ends while the reader takes input. On firmware 4.46.23836, Nickel's `WirelessManager::off()` runs `killall dhcpcd` and waits for it on the main thread.
  - This happens at the end of a sync while reading or of a wake sync, at Skip, and at the end of an opening sync that outlasts the loading screen.
  - The event log records `main-thread-blocked` once and a `main-thread-wait` with the duration of each call. A Clara BW measured about 87 ms, and the wait stays reported.
  - When such a sync ends at sleep, at wake before the reader is shown or at close, the wait runs under the `wifi-off at sleep` or `wifi-off while closing` scope below.
- Smart Wi-Fi power saving can request shutdown only while the device sleeps. A page turn after opening must never trigger the saver.
- On supported firmware 4 builds the guard also reports `nickel-wifi-idle` when Kobalt retries Nickel's watchdog while reading. The retry requires one second without touch. Its `main-thread-wait` measures the whole callback, including permission checks. A veto can produce a wait without a shutdown. Normal logs include waits of at least 50 ms. Enable detailed diagnostics to measure shorter waits.
- The test executables check only work that runs inside event delivery, so a test can inspect saved data between events.

The reader also names these lifecycle scopes explicitly:

- `closing reader`: the reader is being destroyed and cannot accept input. Its destructor persists the informational KOSync timestamp and requests a diagnostic flush bounded to one second.
- `opening status before reader input`: the loading view still owns presentation. Nickel's interface-thread API attempts the status-only update once before the reader accepts input.
- `remembered layout before reader input`: the reader window is still being built. When the opened book's layout, margins or screen density differ from the last layout remembered in the shared settings, Kobalt saves the [reader settings](storage/settings.md) before it accepts input.
- `wifi-off at sleep`: the reader is hidden for sleep, or wake has not shown it yet. The Wi-Fi power saver's `turnWifiOff()`, or `WirelessManager::off()` for Wi-Fi that a cancelled or finished KOSync sync turned on, waits for `killall dhcpcd` on firmware 4.46.23836 or four child processes on firmware 6.0.279225.
- `wifi-off while closing`: the reader is closing and takes no input. `WirelessManager::off()` turns off Wi-Fi that a cancelled or finished KOSync sync turned on.
- `radio switch`: the user turned Wi-Fi or Bluetooth on or off in the Connections sheet, which covers the reader. Nickel's switches wait for child processes on the main thread, as `turnWifiOff()` does above. The wait is recorded as a `wifi-switch` or `bluetooth-switch` `main-thread-wait`.
- `application quits`: Qt has ended the event loop, so no input can arrive. The engine interrupts idle layout at its next checkpoint and joins the worker. The shared profile waits for queued writes and closes. Mac and Android leave this way, and so does Nickel when it quits rather than powers off. `model.main-thread` quits an application while a screen still counts as taking input and checks that the close is not reported and the record survives.
- After a confirmed desktop reset, `desktop profile reset` allows the app to remove the profile after the event loop has ended and the reader window has closed.
- `final native progress before storage handoff`: On ordinary reader exit, USB handoff or shutdown, the reader stops accepting input and waits for its local checkpoint. Nickel's interface-thread API then saves native progress and finishes the reading session.

These scopes permit waits only at their lifecycle boundaries. They do not permit storage waits during reading. The opening status scope replaces the old native opening-progress write and its retries while reading.

- The native tests, the screenshot gallery and the timings run with `KOBALT_CHAPTER_MODE=0`, also set by `cmake/desktop/run-test.cmake`, so books open as Accurate whatever the Rendering preference says. A test that needs Fast calls `renderingMode::setOverride(1)`, and `KOBALT_CHAPTER_MODE=1` in the environment runs a whole suite as Fast.

- Native tests and Kobo report main-thread violations differently.
  - The native tests run with `KOBALT_STRICT_MAIN_THREAD=1`, set by `cmake/desktop/run-test.cmake`. A violation aborts the test and names the operation.
  - To list every violation with its call stack, run the tests with `KOBALT_STRICT_MAIN_THREAD=trace`, for example `KOBALT_STRICT_MAIN_THREAD=trace ctest --preset mac -R lifecycle --output-on-failure -V`. Trace mode logs each distinct stack once and lets the test continue.
  - On Kobo, a violation adds one `main-thread-blocked` event per operation to the event log. `model.main-thread` checks the guard itself.

- Diagnostic event writes run on their own thread. `flushDiagnostics()` waits for that worker and calls the main-thread guard; reader callers must be at a lifecycle boundary. Tests that read `events.jsonl` call it first.

## Focused Fast-engine checks

Build `kobalt-chapter-parity-tests` and `kobalt-fast-surfaces-tests` separately with `cmake --build build/desktop-mac --target <target>` from the repository root. Run each executable with `QT_QPA_PLATFORM=minimal:enable_fonts:freetype`. The parity program compares Accurate and Fast using the built-in Type Tester and link fixtures. It checks links, search and cancellation, saved lists, slice lookups, later-slice selection, reflow, reopening and book end. Percentage scrubbing is explicitly skipped in Fast. Focused desktop checks exercise the chapter slider in Navigate, chapter jumps and adjacent page previews. The fast-surfaces program checks estimated page labels and jump landings.

Pass a complete group name such as `"heading margins"` or part of a scripted scenario name such as `"border above"` to `kobalt-chapter-parity-tests`. The Blaze check fails if the filter matches neither. Omit the argument to run all groups and scenarios.

After building `kobalt-desktop-tests`, run `ctest --test-dir build/desktop-mac --output-on-failure -R '^desktop\.(fastSavedLists|fastBookEnd|fastProgressSurfaces|headerFooterChapterMode|settingsRendering)$'`. These checks exercise the reader controls and opt into Fast themselves. `settingsRendering` changes the mode in both directions without a new book-open event and checks position retention. These focused Mac checks do not establish Kobo compatibility, device latency or coverage of other books.

## Source checks

`tools/checks/source-checks.cmake` searches the sources for patterns that caused regressions before. Checks with exceptions compare their matches with an allowlist in `tools/checks/`. A new match fails, and so does an allowlist entry that no longer matches, so the lists only change on purpose. A change to an allowlist is a decision for the user.

| Check | Allowlist | What fails |
| --- | --- | --- |
| Storage writes in interface code | `storage-io.allow` | `writeJson`, `QSaveFile`, `QSettings`, `QSql*`, `storage::checkpointProfile`, Qt file copy, rename or removal, recursive directory removal, `std::ofstream`, or a file opened for writing with Qt or a literal `fopen` mode in `src/app/` or `src/ui/`, outside a listed function |
| Blocking reasons | `blocking-reasons.allow` | An `AllowBlocking` scope in `src/`, `cmake/`, `platforms/`, `tools/` or `tests/integration/kindle/` with a reason that is not listed. Name a new reason in [Main-thread guard](#main-thread-guard) as well. |
| Forwarded blocking reasons | `blocking-forwarders.allow` | An `AllowBlocking` scope that takes its reason from a caller, outside a listed function |
| Reader names | `reader-properties.allow` | A `"reader_*"` string in `src/`, `cmake/`, `platforms/`, `tools/` or `tests/` that is not listed with its meaning. Only `src/ui/style/widget_theme.h` may name the dark and native color properties directly. Use `WidgetTheme` elsewhere. |
| Short timers | `short-timers.allow` | A literal timer from 1 to 99 ms in `src/app/` or `src/ui/`, outside a listed function. 0 ms is allowed. |
| Storage reports | `storage-reports.allow` | `QSaveFile`, `rename` or `fsync` in a function in `src/storage/` that does not report the wait with `mainthread::BlockingOperation` or `mainthread::blocking`, outside a listed function. The list only gets shorter. |
| Fixed waits in tests | `test-waits.allow` | `qWait`, `msleep`, `QThread::sleep`, `sleep_for`, `drainEvents` or `runFor` with an integer wait of 100 ms or more (plain numbers, `ms`, `s` and millisecond or second constructors) in `tests/`, outside a listed function. Wait for the state instead, for example with `QTRY_VERIFY`. The list only gets shorter. |
| Separate Kobo adapters | None | A file in `src/hosts/kobo/nickel-qt5/` that names the Qt 6 adapter, or the other way round |
| Shared Kobo code | `adapter-switches.allow` | A preprocessor condition on `QT_VERSION`, a direct comparison with it on either side, an adapter include or an adapter namespace, in `src/hosts/kobo/common/` or `src/hosts/kobo/display/`, outside a listed function. Put code that differs in both adapters. The list only gets shorter. |
| Module dependencies | None | A source under `src/` or `tests/integration/kindle/` includes a Kobalt module outside the direct dependencies in `tools/checks/modules.cmake`. List dependencies before their consumers. The Kindle tests follow the host dependencies. The host sources in `src/platform/host_sources.cmake` follow the dependencies of `kobalt_platform`. Quoted includes resolve against the source directory first, including sibling headers. The check covers the Blaze adapter and leaves the upstream library to its own build. |
| Model dependencies | None | An include in `src/model/` that uses `..` or a directory other than `model/` or `QtCore/`. The Qt Core rule below also applies. |
| Support dependencies | None | An include in `src/support/` that uses `..` or a directory other than `support/`, `QtCore/` or `sys/`. The Qt Core rule below also applies. |
| Publication dependencies | None | A direct include of an engine header from `src/publication/`. |
| Reading headers below `reading/` | `reading-leaf.allow` | An include of a `reading/` header that is not listed, in `src/engine/`, `src/storage/`, `src/render/`, `src/platform/`, `src/ui/`, `src/publication/`, `src/settings/` or `src/support/`. These folders sit below `reading/`. The list is empty. The module check also rejects these dependencies. |

In `src/model/` and `src/support/`, use the `QtCore/` prefix for new Qt header names, for example `#include <QtCore/QJsonValue>`. The prefix lets the source check verify the module without a Qt SDK. The check accepts the existing bare Qt Core names in `bare_qt_core_headers`. A consumer that also links Qt Gui or Widgets could otherwise hide a dependency in a shared header.

Run `cmake -P tools/checks/source-checks.cmake` from the repository root, or `ctest --preset mac -R build.sourceChecks`, which also checks that planted matches and stale entries fail. The checks read source text. They do not follow calls through other functions, so a write that a helper hides is a matter for the [main-thread guard](#main-thread-guard).

## Page-turn diagnostics

Kobo builds can log input, render, display-flush and standby events that explain a delayed or doubled page turn. Verbose logging is opt-in at startup through `.adds/kobalt/diagnostics-enabled` or `KOBALT_DIAGNOSTICS=1`, and direct Kobo builds and diagnostic packages enable it automatically. [Page-turn diagnostics](validation/diagnostics.md#page-turn-diagnostics) describes the events and their limits, the Qt5 standby input guard and how to collect a report.

## Test groups

Each test name starts with its group, for example `session.reader-session`. The group is also a label. List the current tests of a group with `ctest --preset mac -N -L <group>`.

| Group | What it runs |
| --- | --- |
| `build` | Build tooling: cache policy, string generation, [source checks](#source-checks), cleanup, the dependency cache, locks and the validation record |
| `model` | Storage, settings, progress, refresh and other portable state, with synthetic inputs |
| `engine` | Blaze layout, publisher markup, fonts, images, search, links, shared locations and the document cache |
| `session` | Reader and book sessions: worker lifetime, source leases, asynchronous results, persistence and recovery |
| `resource` | The image policy and the local resource server |
| `desktop` | Real-widget checks in the desktop app |
| `lifecycle` | The reader lifecycle executable: previews, sleep and wake, orientation handoff, closing, USB and required saves |
| `ui` | Shared input and paint checks on the production canvas, grouped by feature in [tests/integration/reader_ui](../tests/integration/reader_ui/) |
| `component` | Production controls, sheets and license paging |
| `platform` | Portable platform adapters: orientation, font sources, Nickel helpers, native progress, sync network, shutdown and USB |
| `corpus` | The multilingual literary corpus |

The lane labels select a run size. `fast` and `integration` are disjoint, and `ctest --preset mac` runs both. `light` is the routine UI lane. `sanitize` marks the cases that the sanitizer presets run.

- Model checks use synthetic inputs and have no timed network-stall tests. They run in `fast`. `model.annotation-database` makes hundreds of synced profile writes, so it has the 120-second limit of the integration lane. Resource checks use local controlled servers, with no external service, and do not exercise firmware image plugins.
- The portable checks link the core objects through one archive. Desktop UI objects stay separate, so UI edits do not relink them. Component checks link the existing UI objects and use Fusion, like the app.
- Declare reader UI cases and their data slots in `reader_ui.h`. Define them together in the matching feature file. Register the case name in the desktop CMake test list so CTest runs it in isolation. Use `kobalt-reader-ui-tests -functions` to list the cases.
- CTest sets `QT_QPA_PLATFORM=minimal:enable_fonts:freetype`, `QT_STYLE_OVERRIDE=Fusion` and a private `TMPDIR` for every test. The reader UI executable selects the minimal platform itself. Other executables can open visible windows outside CTest. Set the same environment when running a test directly, for example under a debugger. No test probes device hardware.
- Test geometry documents share the window's font inputs, because CREngine uses one font manager per process. Their creation, queries and destruction run on the reader's engine worker, so they never touch CREngine's process-wide state at the same time as the reader.
- Page-tap helpers keep the original pixel center and choose exposed paper when a panel covers it.
- Lifecycle checks use controlled host services for battery, rotation, progress and presentation callbacks. The public position codec runs natively. The lifecycle executable is built by `mac-tests`, not `mac-fast-tests`. Every case has a 120-second process guard and its own profile.
- Lifecycle and preview checks use Type Tester. Focused cases generate their books offline with the same deterministic ZIP writer as the desktop checks. Sensor registrations, paused workers and publication resources are released after each case.

## Book fixtures

`tests/fixtures/cross-reader-progress-test.kepub.epub` is the synthetic KEPUB used to check cross-reader progress. Its SHA-256 is `1dca19f0a6a31cf547e3785e82516ee7489134f194a1d3c78ab2f2c693a13e88`, checked by `engine.reader`. Keep its XHTML whitespace unchanged. The test reads the local fixture and runs no downloaded harness or script.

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

- CTest registers each XHTML page under `tests/fixtures/mixed-writing/` as `engine.mixed-writing.<folder>.<page>`. Each process checks the page as a whole book and in chapter mode. Use `ctest --preset mac -R '^engine\.mixed-writing\.'` to run them all.
  - The test taps over each page. Every letter must be found, inside the paper and on the page that its position opens, and words must not cover each other.
  - `book/` has a vertical and a horizontal chapter written for Kobalt. The `mixed-writing-vertical` and `mixed-writing-horizontal` screenshots show them.
  - `cases/` has small pages that lost, covered or misplaced text before a fix. Name a new page after what it holds.
  - `web-platform-tests/` has unmodified pages from [web-platform-tests](https://github.com/web-platform-tests/wpt/tree/master/css/css-writing-modes). Their 3-clause BSD license is beside them in `LICENSE.md`.
  - To try other pages, pass their files or folders to `kobalt-mixed-writing-tests`.

The full screenshot gallery also uses the international chapters, the Gutenberg editions and the performance books documented in [Screenshots and gallery](validation/gallery.md).

## Profile fixtures

`tests/fixtures/profiles/v1.0-beta.N/` covers the legacy Kobo profiles from betas 1 through 10. Each fixture reproduces the layout in `.adds/kobalt/` after reading the Type Tester. Each profile has the reading position, a text size one step above the default and a bookmark. Betas that support highlights also have the highlight "into". The folders contain only profile files and the root files a device keeps there, such as `config.json`, `uninstall` and `.initialized`. They contain no package, logs or caches. `profiles.json` records the expected values for each beta.

- The profiles for betas 9 and 10 came from runs of the official packages on an emulated Clara BW with firmware 4.
- Betas 1 to 8 were made by a small program compiled against that tag's own storage code. It calls the tag's own save functions with the Kobo paths and options of that release. Values that only the engine produces, such as page counts and `dom_version`, come from running the same release in an emulator. The file names, keys and database schema match those runs. The databases use SQLite's 4096-byte default page size, while the Kobo packages wrote 1024-byte pages. No check depends on the page size.
- `model.legacy-profiles` opens each profile with the current storage code: profile preparation without reset, readable settings, the current database schema, and the same position, text size, bookmarks and highlights.
- `kobo.profile-migration` checks that the Kobo update worker copies the legacy profile into `userdata/` without changing the file contents. It copies `reader-settings.json` as `settings.json` and leaves unrelated files at the root. After the first page, cleanup moves the originals into `userdata/backups/legacy-profile/`.

When a beta is released, capture its profile from a run of the official package. Preserve the layout used by that release and add the expected values to `profiles.json`. For profiles that already contain `userdata/`, check that the updater keeps the existing profile and skips legacy migration. Both fixture tests currently assume the older layout. Never edit an existing profile to make a check pass.

## Temporary files and timing

Shared native fixtures verify their immutable staged asset bundle once when constructing reading-font inputs. Model matrices reuse those paths without retaining font bytes or open files. Desktop rows also reuse the placeholder font registration, while each profile supplies its own optional sideload directory. Asset mutation and recovery checks use separate bundles and retain production verification on every requested check.

- Native checks and screenshot runs use private temporary directories.
  - All native checks and screenshot runs use private working and temporary directories under `build/desktop-mac/test-tmp/`.
  - The CMake parent removes those directories after success, failure, signal termination or timeout. Fast checks default to 30 seconds. The annotation database and diagnostics checks use the 120-second integration budget because they sync large amounts of data to disk. The full screenshot run has 300 seconds.
  - Regression children have a 90-second guard. CTest leaves five seconds after the launcher guard for cleanup. These process budgets detect hangs; they do not change per-action assertions or USB deadlines.
  - Desktop fixtures drain the reader before removing their profiles.
  - Screenshot staging stays inside the parent-owned temporary directory. If replacing a complete screenshot set fails and rollback also fails, the previous set remains outside that directory and the error names its location.
  - Keep the current screenshot set, latest useful failure evidence and incremental caches.

Timing method and measurements are in [Performance and evaluation](validation/evaluation.md).

## Feature coverage and limits

| App feature | Current evidence | Remaining limits |
| --- | --- | --- |
| Startup, opening and closing | Desktop startup, reading, errors and synthetic Qt drag and drop events. Reader sessions cover invalid archives, unavailable resources, source replacement and shutdown. | Native file dialogs, Finder handoff and delivery of drag and drop events by the operating system still need manual checks |
| Rendering and typography | Engine layout, alignment, indentation, line breaking, whitespace, fallback styles, vertical text and MathML; publisher fonts and generic families, IDPF/Adobe font obfuscation, Kobo style removal, Bionic rendering and selection, pages that mix vertical and horizontal text, image scaling, transparent colour and dark mode with near-neutral text and preserved inline and block background contrast, real variable axes and saved typography; desktop font/size interaction | Finite synthetic inputs do not cover every publication, script or font; the broader multilingual corpus is not restored |
| Navigation and reading state | Desktop page turns, chapter selection, search selection and reopen; reader-session turns, rotation, source anchors and non-linear sections | Physical buttons and device rotation sensors need platform validation |
| Search | Original Unicode, combining text, inline markup, soft hyphen, page/chapter boundary, context spacing and duplicate-result assertions; real-widget search/selection; session cancellation and reflow | Broader real-publication and language corpora remain finite |
| Links, footnotes and word selection | Link classification, decoration, note boundaries and limits, hidden notes and exact return. Unicode, punctuation, word geometry and cross-page selection. Reader tests open footnotes, visit passages and return. They cancel, confirm and retry website links with a controlled browser callback. | The native suite does not launch an external browser |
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
