# Release evaluation

A release evaluation compares a candidate with a baseline. It records the same tests, screenshots and timings for both, and it writes a report of the differences. The person or agent who reads the report decides whether each difference is expected from the commits between the two. Use it before a release and while you make a subsystem faster.

Run commands from the repository root on macOS or Linux using the [desktop build prerequisites](building.md). Keep both revisions on the same host and Qt SDK. On a development Mac run outside the agent sandbox.

## Unified evaluation

Run the paired workflow from the checkout containing the evaluator. Both revisions must be available in local Git history.

```sh
./start.sh evaluate --base v1.0-RC.1 --target develop
```

The launcher resolves both commits once and evaluates isolated exports. The target defaults to `HEAD`. Local edits to reader code stay out of both builds. Use `--qt-prefix /path/to/qt` to select a native SDK. The evaluator checks the selected Qt package in each build cache against the requested kit. Reconfigure a mismatched cache before continuing. It configures its own desktop preset and reuses the exports in `build/eval/`. The standalone baseline and latest pointers stay unchanged.

| Profile | Coverage |
| --- | --- |
| `--profile quick` | Light tests and gallery, a Hybrid reading and upgrade check, paired core measurements |
| `--profile complete` (default) | Full native tests with all variants, gallery, reading and upgrades across the rendering modes, candidate sanitizer checks, full performance suite and separate resource gate |
| `--profile release` | Complete desktop evaluation plus paired physical reader evidence |

Use `--jobs N` to choose a positive worker count for desktop builds, CTest (including sanitizer checks) and gallery capture during preparation. Choose N from idle cores and available memory. A smaller positive `JOBS` in the environment limits all three. Smaller positive `CMAKE_BUILD_PARALLEL_LEVEL`, `CTEST_PARALLEL_LEVEL` and `KOBALT_GALLERY_JOBS` values limit their respective steps. The gallery supports up to 32 workers. The manifest records the selected counts. Omit the option for the usual presets. Dependency recipes, device builds and timed runs keep their own settings.

The console prints the run directory under `build/evaluations/`. Follow `manifest.json` for progress and `logs/` for each step. Independent steps continue after a failure. The command exits zero only for `passed`. Check `summary.json` for `failed`, `incomplete` or `needs_review` and the reasons. Open `index.html` to inspect differences before making a release decision. Preserve the whole directory together, including `base/`, `target/`, `reading/`, `compare/` and, when requested, `resources/`. A failed setup before the run starts can leave only logs.

Use `--prepare-only` to reserve a separate quiet measurement window. This stops after preparation, including tests and device collection. Then run `./start.sh evaluate --resume ID` with the printed ID under the same conditions. The checkpoint checks the host platform, configuration and performance binaries. After a timing interruption, the same command moves partial measurements to `interrupted/` and starts every pair again. Completed bundles cannot be resumed.

If a `complete` run with full galleries stops after reading and before a sanitizer result, use `./start.sh evaluate --resume ID --prepare-only --jobs N`. This checks the desktop evidence, preserves earlier failures, archives partial sanitizer logs under `interrupted/` and restarts the sanitizer checks. It stops before measurement. Older runs without a desktop fingerprint require an interrupted sanitizer log. The evaluator checks export metadata and binary timestamps and records `legacy_resume` because the original binary hashes are unavailable. For other interruptions during preparation, start a new evaluation.

The two subjects alternate order in successive performance pairs. A noisy comparison can add one batch of two pairs. The expanded comparison retains every original sample, with the first report under `initial/`. See [Machine load](#machine-load) for timing requirements. When a full gallery book is unavailable, the command records missing coverage and runs the light gallery and core timings on both sides. A `--fixture-bundle` ZIP (absolute path or HTTPS URL) requires the approved `--fixture-sha256` digest. This explicitly selects a different book snapshot for both exports. The manifest records that choice.

Each process must include samples for every selected scenario. Check the process log for missing IDs. Each side’s `meta.json` records load, power and low-power mode at each launch in `measurement_hosts`. A power change during measurement requires review.

### Physical reader evidence

The default desktop profiles never install a package. For a release, prefer importing an already collected [Kobo pair](#compare-two-packages-on-the-same-kobo) with `--profile release --device-pair /absolute/path/to/pair`. The directory must contain the original `base/` and `target/` results. A missing pair leaves the release evaluation incomplete.

The summary lists manual USB and power-off saves that were not checked. It also lists matching skips for desktop scenarios that require the notes or large-book fixture on a Kobo. Other skips or different outcomes need investigation. A failed manual save blocks the release.

For an automated Kobo lab, pass `--profile release --device-runner /path/to/program --device-target qt5` (or `qt6`). The explicitly supplied runner owns device selection, backup, isolated test books and profile, installation, collection and restoration, including recovery after interruption. The workflow never selects a reader automatically. The runner receives `run --package ZIP --target KIT --output DIR`, plus `KOBALT_EVAL_PAIR_ID`, `KOBALT_EVAL_SIDE` and `KOBALT_EVAL_PAIR_CATALOG` in the environment. Before invoking the runner, the workflow compares both exported catalogs with paired scenarios enabled. The runner must install the file named by `KOBALT_EVAL_PAIR_CATALOG` verbatim on both sides. It must return the complete paired `scenarios.jsonl` in that directory with the corresponding pair ID, commit and hardware header. The evaluator verifies the baseline against the paired catalog for its exported revision before invoking the runner for the candidate. A missing row, wrong sample count, nonnumeric measurement or mismatched header stops the device run. Inspect `logs/base.verify.log` in that case. Keep reader identity, firmware, Qt, suite and book fixed. Inspect `logs/device-pair.log` if validation refuses the pair. Continue to run the platform-specific checks below for other supported readers.

## Record runs

```sh
cmake -DRECORD_BASELINE=ON -P tools/eval/run.cmake
cmake -P tools/eval/run.cmake
cmake -P tools/eval/compare.cmake
```

The first command records a baseline. The second command records the current working tree after your changes. The third command compares the newest run with the baseline and prints the path of `report.md`.

`run.cmake` accepts these options:

| Option | Effect |
| --- | --- |
| `SUBJECT` | `worktree` (default) measures this checkout as it is, including uncommitted changes. A commit, tag or branch name exports that revision with `git archive` into `build/eval/<label>/src` and measures the export. No checkout or branch is created. |
| `PROFILE` | `quick` (default) runs the light tests, the light screenshot set and three performance processes. `release` runs the full native suite, the full screenshot gallery, five performance processes and the device scenarios when a device runner is set. |
| `PARTS` | Overrides the profile's parts: `tests`, `screenshots`, `perf`, `device`. |
| `JOBS` | Sets desktop build, CTest and gallery workers as in [unified evaluation](#unified-evaluation). |
| `RUNS` | The number of performance processes. `0` only exports and builds the subject and records no run. |
| `SUITE` | Runs only the scenarios of a suite in the scenario file, such as `core`. `KOBALT_PERF_SUITE` in the environment does the same. See [Core performance suite](#core-performance-suite). |
| `SCENARIOS` | Runs exactly these scenarios of `tools/eval/scenarios.json`, separated by semicolons or commas. |
| `PATCH` | A patch to apply to an exported revision. It never applies to the working tree. |
| `DEVICE_RUNNER` | The external device runner. `KOBALT_DEVICE_RUNNER` in the environment does the same. |
| `DEVICE_TARGETS` | The device builds to measure. The default is `qt5`. |
| `KEEP_DEVICE` | Passed to the device runner to reuse one prepared device between runs. |
| `RECORD_BASELINE` | Makes this run the baseline for later comparisons. |

A run builds everything first and measures afterwards, so no build competes with a timing. A part that fails, such as a test, a screenshot scene or a performance process, is recorded in `meta.json` and the run continues, so the report still shows everything else. A run that stops early leaves its directory with a `.partial` suffix as evidence; delete it when you no longer need it. Each run writes `build/eval/<label>/runs/<time>/`, with `-2`, `-3` and so on after the time when an earlier run of the same label started in the same second. A working-tree label contains the commit and, for a modified tree, a hash of the changes. A run directory holds `meta.json`, `tests.xml` from CTest, `tests.log`, a copy of the screenshots and their manifest, one `perf-<n>.json` for each performance process, and `device-<target>/` for each device target. `build/eval/baseline.json` and `build/eval/latest.json` point at the recorded baseline and the newest run.

An exported revision needs its own Mac and performance builds the first time. The export copies the screenshot books. Each run fills in missing dependency and font archives from the [shared cache](building.md#dependency-cache) after verifying their checksums. If configuration failed because an archive was missing, populate the shared cache and rerun the same command. The export keeps its existing build outputs.

The export builds its dependencies in its own `build/dependency-cache/` for Mac and device builds. Revisions from before the shared cache receive the same archives in their platform build directories. On the measured Mac, configuring and building a new performance directory took about a minute. Remove old exports from `build/eval/` when you no longer need them.

## Compare runs

```sh
cmake [-DBASE=baseline] [-DTARGET=latest] -P tools/eval/compare.cmake
```

`BASE` and `TARGET` accept `baseline`, `latest`, a label or a run directory. A label selects its newest run other than the target, so the same label on both sides compares its two newest runs. The report goes to `build/eval/compare/<base>__<target>-<run>/`:

- `report.md` lists the timing changes first, then the tests, screenshots, performance, device results and changes.
- `report.json` holds the same data for tools.
- `screens/` holds base, target and difference crops for every changed screenshot.
- `commits.txt` and `changes.txt` list the commits and the changed files between the two subjects.

The report compares tests by name. It lists tests that newly fail, newly pass, were added or were removed.

Device comparisons retain failed and skipped scenario outcomes and their reasons, even when they have no timing samples. A previously completed scenario missing from a candidate device run is reported. A run that did not request or collect device results is not treated as missing scenarios.

The report compares screenshots by checksum. For each changed image, it gives the number of changed pixels and their bounding box. Some screens change on every run by design. `tools/eval/eval.json` lists them with the reason. The About screen shows the source commit and whether the tree is modified. The annotation-export screens show the export time and a temporary path.

A metric that only one run measured is listed under the table and not compared. The report compares each timing metric as the median of the process medians. A slow process then counts once, not once per sample. The spread is the median absolute deviation between processes, relative to the median. The verdict is:

- `slower` or `faster` when the change exceeds the metric's band and its absolute floor;
- `noisy` when the change exceeds the band, but the spread of either run is larger than the band and the change is not much larger than that spread;
- `same` otherwise.

When both runs come from [`quick.cmake`](#core-performance-suite), their processes ran in pairs, and the `Paired change` column gives the median change within a pair and the smallest and largest change of a pair, such as `+4.2% (+2.9% to +6.0%)`. A pair runs one process of each side right after the other, so slow changes of the machine, such as heat, cancel out. The verdict does not use it.

`touched_by` lists the changed files under a metric's source paths. A flagged metric that no changed file touches is reported as unexpected.

Linux pins each performance process and its worker threads to the first logical CPU allowed by the host. To select CPUs, set `KOBALT_PERF_CPUS=2` or a list such as `KOBALT_PERF_CPUS=2-3,6` on both runs. The runner checks the effective CPU list and records it in the run metadata. The comparator skips timings from different CPU lists and fails the resource gate for those comparisons. In a virtual machine the IDs identify guest CPUs.

On macOS each performance process launched by the preset runs under `taskpolicy -t 0 -l 0`. This leaves individual core placement to macOS. Without it, macOS moves whole processes between fast and slow cores, and medians of the same build differed by up to 70% on the measured Mac. With it, they stayed within about 20%, mostly within 10%. Timings compare only on the same machine. The report tells you to measure again when the machine model, the power source or Low Power Mode differs between the runs. Do not run builds or other heavy work during a run.

## Machine load

Only one evaluation runs at a time. `run.cmake` takes the lock `kobalt-load/evaluation.lock` in the Git common directory, so all worktrees of the repository share it. When another evaluation holds the lock, the run prints `Waiting for another evaluation to finish` and continues when the other run ends.

Each Kobo build holds its own lock file in `kobalt-load/builds/` while it runs. This applies to `cmake/kobo/build.sh`, the `mac-kobo-checks` target and the whole of `tools/ci/validate.sh`. After its own build step, the evaluation waits until these builds end and prints `Waiting for a Kobo build to finish before the measured steps`. A Kobo build that starts while an evaluation runs prints a message and waits until the evaluation ends. The device builds of an evaluation do not wait, because the evaluation started them. To stop a wait, stop the build or the other evaluation.

The operating system releases each lock when its process ends, so a crashed run or build leaves no lock behind. A lock file that stays on disk without an owner has no effect. The fast check `build.loadLock` covers the evaluation lock, the wait for a registered build and a stale registration in a scratch lock folder, without Docker or a real evaluation.

Other heavy work does not register, for example native test runs, desktop builds, Android builds and device emulators. Do not start it during a run. Kobo build containers also have a CPU limit; see [Building](building.md#kobo).

## Calibration

The default bands in `eval.json` are 15% for micro-benchmarks, 20% for end-to-end scenarios, 25% for device scenarios and 10% for memory. The comparison uses `floors_ms` for times, `floors_kib` for memory, `floors_bytes` for byte totals and `floors_count` for counts. Linux desktop block writes use the byte floor converted to 512-byte units. Measure the noise on your machine before you rely on them:

```sh
cmake -P tools/eval/run.cmake
cmake -P tools/eval/run.cmake
cmake -DBASE=<label> -DTARGET=latest -DCALIBRATE=ON -P tools/eval/compare.cmake
```

Both runs must measure the same subject. `CALIBRATE` adds the pair to `build/eval/calibration.json`. Each metric's band allows 1.5 times the largest change seen between same-subject runs, measured as a ratio, and at least 5%. Comparisons use these bands once three pairs are recorded; before that, they use the defaults. Record several pairs, at different times, before you treat a verdict as a gate. The evaluation does not fail a build; it only reports. The one exception is the [resource gate](#resource-gate) with `-DGATE=ON`.

## Mac performance scenarios

`kobalt-desktop-tests --perf FILE` runs the performance scenarios in one headless process and writes raw samples to `FILE`. `cmake --build --preset mac-perf` builds the RelWithDebInfo directory `build/desktop-mac-perf` and writes `build/desktop-mac-perf/perf/perf.json`. Configure it once with `cmake --preset mac-perf -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"`. The first run downloads the pinned War and Peace edition into `build/screenshot-books/`. `KOBALT_PERF_FILTER` selects scenarios by the start of an identifier. A list separated by commas selects exactly the identifiers it names; end a single identifier with a comma, such as `page.turn,`, to select it without `page.turn.chapter`. A micro-benchmark group, such as `text.`, runs whole when the list names one of its scenarios. `KOBALT_PERF_REPETITIONS` sets the repetitions; the default is five. `KOBALT_PERF_EVENTS=FILE` keeps the reader's diagnostics events from the run in `FILE`, for audits of a single scenario. Use an absolute path, because the process runs in a temporary folder. The reader rotates its log at 128 KiB, so `FILE` holds only the newest part of a long run. `kobalt-desktop-tests --watch` runs the scenario file in a visible window at real speed and prints each scenario as it starts, so a person can follow the run. It saves no timings. It is the only mode that opens a window, so run it only when someone asked to watch.

Micro-benchmarks lay out and draw text with new content in each sample, so the layout cache cannot hide the work: a dictionary entry, a footnote, the AGPL notice, a page draw, a wrapped label and an elided title.

All other scenarios come from `tools/eval/scenarios.json` and run through the reader's built-in scenario player, in the production desktop window. A scenario names its book, an optional rendering mode (see [Resource gate](#resource-gate)), optional `setup` steps that run once, the `steps` of one sample, `after` steps that tidy up between samples and `teardown` steps that run at the end. Steps press a control by its object name, hold a word or a link found by its text, send a page key, wait for a control to appear or close, wait for the reader to settle, wait for a diagnostics event, let a fixed time pass (`wait_ms`), open or close a book, and remove the disposable caches of a book (`forget`). On a Kobo, `wait_ms` counts real time, including time in standby. The player keeps the device awake for the whole run: Kobalt's `PowerManager::canSuspend` hook answers false, so Nickel's standby does not stretch waits and samples. A kernel wake lock does not work for this, because Nickel reads `/sys/power/wakeup_count` on its GUI thread before each suspend and that read waits while a lock is held, which freezes the reader and the run. A scenario that sets `"standby": true` lets the device suspend while it runs. An event step can require more fields with `where`, such as `{"operation":"wifi-off"}`. With `"earlier": true` it also matches the events that earlier steps of the same sample skipped or passed over, for work that can end before or after the step. With `as`, the sample refers to the matched event by that name, so a sample can keep several events of one kind. A `mark_end` step ends the time since `mark`, so later steps can wait for more events without adding to the sample. A `native-sync` step starts the host's own store sync, as its sync button does, and does not wait for it to end. When a sync from an earlier sample still runs, the step first waits for it to end, at most 5 minutes or the step's `timeout`. A scenario that needs it lists `native-sync` in `needs`; the Mac player skips it. A `{"wifi":"off"}` step turns Wi-Fi off on the host and waits until the radio is down, at most 15 seconds or the step's `timeout`. It does nothing when Wi-Fi is already off. On a Kobo it calls Nickel's `WirelessManager::off()`, the same call that KOSync makes after a sync that it connected for. The call waits on the main thread in its own declared scope, `scenario wifi step`, and is timed as `scenario-wifi-off`, so it is not mistaken for KOSync's `wifi-off`. A host without it skips the scenario; the Mac player is such a host. A `kosync` step sets a KOSync account in memory for the rest of the scenario. Its optional `interval_ms` replaces the time between automatic syncs while reading, so a scenario does not wait 30 seconds for each sync; the saved account is not read or written, and the account ends with the scenario, also after a failure. The reader has settled when its engine has no work queued or running, including drawing the pages beside the current one. A page key sent earlier waits for that drawing or misses the page cache, so a sample would measure the race instead of the turn. A list of names or points in a step takes the next entry in each sample. The sample is a field of a diagnostics event, the time since a `mark` step, or the process's memory from a diagnostics event. The player sends taps and holds through the window system, as real input arrives. After a panel or pop-up closes, the reader ignores a tap where its close cell was for 400 ms. A press step first waits until that guard ends, as a person would, so the guard does not swallow it; the wait comes before the sample. Page keys call the reader directly and skip its filter for page turns less than 200 ms after the last one, so a sample measures the turn and not the filter. It is compiled only into the test executable and into evaluation packages. A check scenario adds steps that compare values instead of timing them; see [Device checks](#device-checks).

The scenarios cover book opening and closing, page turns, a page turn back into the previous chapter, the reading menu, a text-size change, long and short dictionary entries, a long footnote, Settings, Acknowledgments, the licence notice and memory use. The word-spacing and tracking scenarios open their Styling sheets and wait for the sample to paint. Their panel-open events use panel styling and include sample_ms for construction and the wait for the rendered sample. Pending sample renders, including cancelled jobs, keep the reader busy until their results reach the GUI thread. They use the benchmark book, a small notes fixture and War and Peace. The `resources.` scenarios measure the CPU time, memory and storage writes of opening, background layout, page turns and closing; see [Resource gate](#resource-gate). On the Mac, a substituted dictionary service gives "set" a long entry and other words a short one, as a real English dictionary does.

`book.open` closes the open book, reopens it at the saved position and samples `reader-shown`. `book.close` turns a page and closes the book, and samples `book-close`. On the measured Mac, a close took about 125 ms while picker fonts were added to Qt's font database, because removing them made Qt rebuild that database. With private picker fonts it takes about 22 ms. `book.open.large` removes the disposable caches and opens War and Peace, so each sample parses and lays out the whole book. `reflow.font-size` taps the larger and smaller text-size buttons in the reading menu, in turn. While the menu is open, only a preview of the current chapter reflows, so the scenario times the menu's close until the reflowed book page has rendered. It also records the engine's `render_ms`. `memory.reading` records the resident size after the reading scenarios, and `memory.peak` the peak resident size at the end of the run, both in KiB. Both depend on what ran earlier in the process, so compare them only between runs with the same filter. `memory.kobalt.reading` and `memory.kobalt.peak` record the same values minus the resident size when the first book began to open. The reader logs that base as `base_rss_kib` in a `memory-base` event. On a Kobo the base is Nickel with Kobalt loaded but not yet reading, taken before Kobalt prepares the last book after a restart, so these two show Kobalt's own share without the host, and Qt 5 and Qt 6 compare directly. On the Mac the base is the app before its first book.

The `panel.styling.widows` and `panel.styling.page-spacing` scenarios separate entry from prepared previews. The `.entry` timer starts before pressing Styling and ends when the preview has painted. This includes paging to the requested row if necessary. Its stages also report the modal event and sample wait. The `.prepared` scenario opens and closes the requested sheet once before measuring cached reopening. Compare both metrics because timing only the modal can hide work moved into the tab.

After a timing fails, the player opens the book again for the next scenario that requests it. This clears any panel left over from the failed step. The failure remains in the report. The extra opening occurs before sampling.

The paired Kobo comparison also measures Word spacing, Justification tracking and Widows and orphans in two modes. Each dialog has its own row for each mode. Compare the same mode across builds.

| Mode | Before opening the menu | Before tapping the dialog |
| --- | --- | --- |
| `panel.styling.interactive.*` | Wait for the reading page to settle. | Pause 500 ms between navigation taps, including the tap that opens the dialog. |
| `panel.styling.settled.*` | Wait five seconds on the reading page with the menu and Settings closed. | Wait 1.5 seconds on the Styling tab after the choice appears. |

The player opens each dialog once to warm up, then records five samples. Each sample starts from the reading page. The `panel-open` event measures the dialog through its first paint. Its `total_ms` excludes navigation and the pauses. The run duration includes both. The original entry and prepared timings remain separate.

These cases have `opt_in` and `paired` set in the catalog. The paired installer enables them on both sides before hashing the suite. For an individual check, use `panel.styling.interactive.` or `panel.styling.settled.` as the scenario filter.

On desktop, run `KOBALT_CHAPTER_MODE=2 cmake -DPARTS=perf -DSCENARIOS=loading.first,book.open -DRUNS=7 -P tools/eval/run.cmake` to compare the first Hybrid opening with reopens. Leave `KOBALT_PERF_REPETITIONS` unset. Each process starts with a new profile. The opt-in `loading.first` scenario opens the benchmark book once without a setup open. Its `reader-shown` timer excludes process startup and fixture preparation. Later opens reuse the process. The operating system can cache files across all runs. On Kobo the player starts with a book open, so this scenario cannot measure the first opening there.

Set `KOBALT_PERF_FONT_DIRECTORY` to an absolute directory to include sideloaded fonts in desktop player scenarios. Leave it unset for bundled fonts alone. Use the same files on both sides. Check each result for `fixture.sideloaded_font_directory`. A value of `true` means you supplied a directory. It does not confirm that the reader found any usable fonts.

Both revisions need the same scenario and desktop fixture. An older revision can skip `loading.first` and ignore the font directory. In that case, use `PATCH` to apply the benchmark changes from `tools/eval/scenarios.json` and `tests/integration/desktop/desktop_perf.h` to the exported baseline before comparing timings.

The opt-in `panel.percentage-format`, `panel.stats`, `panel.appearance.text.prepared`, `panel.fonts.reader` and `panel.fonts.header-footer` scenarios time the opening tap until the target widget is visible. The Text scenario checks that the reader received its prepared controls before the tap. Run each scenario in a fresh process to compare first opens.

`panel-open` events time a panel from the input that opens it until its first paint has finished. They record `total_ms`, the synchronous `open_ms` and `paint_ms`, plus `range_ms` and `lookup_ms` for the dictionary and `details_ms` for a footnote. Settings splits its synchronous part into `build_ms` (ensuring the Settings panel is attached), `prepare_ms`, `fonts_ms` (the font rows), `controls_ms`, `fit_ms` (fitting the rows) and `open_ms`, which is then the reader refresh. `page-turn-painted` records the turn until the page paints. `render_ms` ends when the reader starts to paint: it covers the engine's page and the wait on the GUI thread. `paint_ms` covers the changed area, the paint and the flush. On some screens the flush only queues the update, and the screen composes it on the GUI thread later. That time is not part of the event, but a following input waits for it.

Settings Search reports its own `panel-open` event with `panel` set to `settings-search`. `build_ms` covers creating or reusing the search controls. `open_ms` includes showing the keyboard. Indexing starts after the search field paints, so this event measures opening the panel. It does not measure when the results are ready.

`reader-shown` times a book opening from the open request until the first reader page has painted. `total_ms` covers these stages.

- On Kobo, `prepare_ms` measures the time before loading the reading state. It is separate from `engine_ms`.
- `engine_ms` includes the reading state and the first frame. In Hybrid mode, `full-document-ready` records when the layout of the whole book is ready. This can happen after the first page appears.
- `window_ms` includes creating or reusing the reader window, binding the book and sizing the window. On Kobo, `reader-prepared-window` records when Kobalt uses the hidden window it prepared in Nickel's page stack.
  - `build_ms` is the window's own construction, with one `build_<part>_ms` per part, such as `build_menu_ms`.
  - The reader prepares panels before showing the first page. The `reader-shown` event reports `upfront` in `panel_preparation`.
  - `reader-controls-prepare` includes applying the prepared theme and constructing the toolbar, scrubber, Text and Layout controls, hidden panels, and the Display and Zen pages of Settings. The host prepares them when Nickel starts, when the Kobalt Library loads, or during a direct book opening. The preparation runs one part at a time, so that input can run in between. The log has one `reader-controls-prepare` operation for each part, and their sum is the total work. An opening that starts earlier creates the missing parts at once.
  - On a normal close in Nickel, `reader-window-move` measures hiding the reader and moving it to the next page. `reader-window-release` measures removing the book and its callbacks. `reader-window-parked` gives the remaining widget count. A subsequent `reader-controls-prepare` can replace discarded panels after `book-close`.
  - During opening the reader attaches the prepared controls and binds them to the book. The `reader-panel-<name>` operations time panel attachment. `build_panels_ms` includes panel attachment, appearance and Settings binding. `panels_built` counts attached overlay panels at first paint. `widgets` counts widgets in the reader.
- `wait_ms`: waiting until the window may be shown, for example for a pending sync.
- `show_ms`: from handing the window over until its page has painted. `theme_ms` is the first theme pass inside it.

`book-close` times a close from the close request until the reader has finished closing. `sync_ms` is the time spent on storage: `checkpoint_ms` for the reading position checkpoints, `native_ms` for the progress written back to the native library, `session_ms` for ending the native reading session and, on Kobo, `profile_ms` for closing the profile database. `total_ms` covers the whole close.

`sleep_capture_ms` measures the synchronous sleep backdrop capture. `sleep_dispatch_ms` measures handing that backdrop to the platform. Kobo's committed-token lookup and persistence run on a worker and can continue after `book-close`; they are not included in `sync_ms`.

These events do not sync the log to storage, so they do not slow the reader.

## Core performance suite

The core suite answers in a few minutes whether a change makes the main reading paths slower or faster. The `core` entry of `suites` in `tools/eval/scenarios.json` lists its scenarios. They cover opening, pagination, page turns, panels, setting changes, closing and memory, in the benchmark book.

The five scenarios below were added for the suite. They are opt-in, so a run without a filter, such as a release evaluation, runs the same scenarios as before and its memory metrics stay comparable with older runs:

- `contents.panel` times the Contents button until the chapter list shows and the reader has settled. The reader attaches the panel before the first page paints. The first sample includes showing the chapter list for the first time.
- `contents.jump` times a chapter in the list until Contents has closed and the reader has settled on the page of that chapter.
- `settings.dark-mode` times the Dark mode option in Settings until the engine has rendered the page in dark mode, the reader reports dark mode and the reader has settled. `render_ms` is the engine's render. No event marks the paint of the dark page, so the sample ends when the reader has settled. Each sample turns dark mode back off afterwards, outside the sample.
- `settings.text-size` times Apply in the Text size dialog, one step larger, until the reader has rebuilt its controls, Settings is back and the reader has settled. `rebuild_ms` is the `reader-overlay-rebuild` operation. Each sample returns to the previous size afterwards, outside the sample.
- `book.close.library` times a close until the reader is gone, the host is idle and the Library has painted. `book_close_ms` is the close itself, as in `book.close`, and `library_paint_ms` the Library's paint. The test profile has an empty Library, so the paint is short.
- App startup is not in the suite. The performance process creates the window before the scenario player starts, so the player cannot time a launch.

### Compare with a base

```sh
cmake -DBASE=develop -P tools/eval/quick.cmake
```

`quick.cmake` compares the working tree with a base revision on the core suite:

1. It builds the base and the working tree with `run.cmake -DRUNS=0`. The base is exported once per revision and patch into `build/eval/<label>/src`, so a repeat only builds the working tree, incrementally.
2. It runs the performance processes in pairs, one base and one target process each, and changes the order from pair to pair. Each process is a `run.cmake` call with `RUNS=1`.
3. It pools each side's processes into one run, compares the two runs with `compare.cmake` and prints the paired change of each scenario.

| Option | Effect |
| --- | --- |
| `BASE` | The base revision. Required. `worktree` measures the working tree on both sides, which shows the noise of each metric on this machine. |
| `PATCH` | A patch to apply to the exported base. |
| `TARGET` | `worktree` (default) or a revision. |
| `TARGET_PATCH` | A patch to apply to an exported target. |
| `SUITE` | The suite, `core` by default. `KOBALT_PERF_SUITE` in the environment does the same. |
| `SCENARIOS` | Exactly these scenarios instead of a suite, such as `-DSCENARIOS=page.turn`. |
| `PAIRS` | The number of process pairs, 3 by default and at least 2. With an odd number the base runs first in one pair more than the target. |
| `QT_PREFIX` | The Qt SDK, passed to every `run.cmake` call. Needed in a checkout without a configured `mac` or `linux` preset. |
| `REPETITIONS` | `KOBALT_PERF_REPETITIONS` for every process, 3 by default. |

Both sides run the scenarios that both scenario files have, in the order of the file, so the state that earlier scenarios leave in a process is the same. A scenario that one side does not have is left out on both sides, with a message. A scenario with different steps on the two sides is run, with a warning, because its timings may not mean the same.

Read the printed list first. `+4.2% (+2.9% to +6.0%) (slower)` means that the target took 4.2% longer in the median pair, that the pairs ranged from 2.9% to 6.0% longer, and that the change is beyond the metric's band. A wide range means that one pair disagreed. Judge a change against the noise of its metric. Then read `report.md` for the stages and the resource metrics.

Two comparisons of the same source on the development Mac moved the metrics by these amounts:

| Paired change between same-source runs | Metrics |
| --- | --- |
| Under 3% | `book.open`, `book.close`, `book.close.library`, `contents.jump`, `memory.kobalt.reading`, `resources.open.cold`, `resources.layout`, `settings.dark-mode` |
| Up to about 7% | `settings.text-size`, `panel.dictionary.short`, `contents.panel` and the `cpu_ms` stages of the resource scenarios |
| 15% to 35% | `page.turn`, `page.turn.chapter`, `panel.settings`, `reflow.font-size` |

- A page turn takes about 0.5 ms on the Mac, below the 1 ms floor of end-to-end metrics, so `page.turn` and `page.turn.chapter` are never flagged there. Use `resources.turn.forward:cpu_ms` and `resources.turn.backward:cpu_ms` for the cost of a turn on the Mac.
- The wall time of the resource turn scenarios includes their quiet second, so it does not change.
- For a metric in the noisy group, add pairs, or run `-DBASE=worktree` first to see its noise.

On the development Mac, the core suite takes about 27 seconds per process. A repeat comparison after a one-line change took about 3 minutes: 7 seconds to build and 164 seconds to measure and compare. One scenario, `-DSCENARIOS=page.turn`, took 7 seconds. The first comparison with a new base also exports and builds the base and its dependencies, which took about 4 minutes more.

Linux runs the same command. Every process of a comparison is pinned to the same CPUs, as `run.cmake` pins them; set `KOBALT_PERF_CPUS` to choose them. In the pinned Linux image, in a container on the development Mac, a same-source comparison of the core suite took about 3 minutes. Its noise was larger than on the Mac: up to about 18% for the close scenarios and 8% for `book.open`, `contents.jump` and `contents.panel`.

To run the suite without a comparison, add `-DSUITE=core` to `run.cmake`, or set `KOBALT_PERF_FILTER` to its list for `cmake --build --preset mac-perf`.

### Compare with an older release

An older revision runs its own scenario file and its own player. The player understands a list in `KOBALT_PERF_FILTER` only from the change that added the suite. Pass that change to the base as `PATCH`, with any new scenarios that the base's controls support, copied unchanged. Without it, the base's player matches only the first scenario of the list, and `quick.cmake` stops because a base process did not run the others.

Some events measure less on newer revisions:

- `book.open` and `window_ms` include attaching hidden panels to the book. A Kobalt Library or Nickel startup can construct the controls before the book opens.
- `panel.dictionary.short` closes the dictionary by tapping the page on newer revisions, so its steps differ from older ones.
- `settings.text-size` needs the Text size dialog, and `book.close.library` the `library-page-paint` operation. On a revision without them, leave the two scenarios out of the patch.

## Resource gate

The `resources.` scenarios measure what the main reading cycle costs in CPU time, memory and storage writes. They run in every performance process, after the other scenarios, so they do not change `memory.peak`. They open the benchmark book in Hybrid, whatever the preference or `KOBALT_CHAPTER_MODE` says: a scenario with `"rendering": "hybrid"` sets the rendering override until it ends. The phases run in this order:

| Scenario | Starts | Ends |
| --- | --- | --- |
| `resources.open.cold` | after the caches of the book are removed | the first page has painted and the reader has settled |
| `resources.open.warm` | after a close of the book with its whole layout | the same |
| `resources.layout` | after a cold open has settled | the whole book is laid out (`full-document-ready`) and the reader has settled |
| `resources.turn.forward` | the whole book is laid out, at Chapter 1 | each sample is one turn: the page has painted, the reader has settled and one second has passed |
| `resources.turn.backward` | where the forward turns ended | the same, one turn back |
| `resources.close` | the whole book is laid out | the reader is gone and its saves are done |

Before each `resources.close` sample, the player opens a fresh copy of the benchmark book and waits for `full-document-ready`. A Kobo can keep the previous layout in memory and reopen it without sending that event. Opening and layout take place outside the timed interval.

Removing the book cache leaves its saved reading position in place. The warm scenario turns three pages before each measured reopen, so the cold and warm scenarios can resume on different pages. macOS opens do not use the parsed-book disk cache, and either scenario can reuse the operating system's file cache. A comparison that measures the effect of the parsed-book cache needs a host that uses it and the same saved position in both runs.

The second after each turn is quiet time, as a reader pauses. A write that a turn schedules for up to one second later counts for that turn, so the turn samples measure CPU time, not the speed of the turn. `page.turn` measures that. Hybrid starts the background layout only after three page turns, as a reader who has started to read. `resources.layout` turns three pages, so it also includes the two-second quiet time before the build starts. Use its CPU time, not its wall time.

The player waits for the visible reader to paint its first page and finish preparing neighbouring pages. Otherwise it can start a turn or close a book while the first paint is still pending. When comparing an older revision, apply the same first-paint check to its automation interface with `PATCH`.

After each timed trial and its `after` steps, the player processes deferred Qt deletions. This releases dismissed panels and their previews before the next trial. Without this step, the player can keep them alive until the entire suite returns to the main event loop.

A diagnostics event wakes the scenario player when it matches the current step. A held press uses one timer until release. For host state such as reader activity or widget visibility, the player checks immediately and then every 16 ms. A close also checks when the host emits `book-close`. This wakes the player as soon as the reader is gone and the host is idle. A host that emits no close event or becomes idle after that event uses the periodic check. Other timed steps that wait for host state can include that detection delay. Earlier players polled every millisecond, which also counted the polling work in CPU samples. Use the same player version to compare those measurements.

A sample is the time from `mark` to `mark_end`. With `"resources": true` in `sample`, the player also reads the counters of the operating system at both steps and adds the difference as stages. The reader has no write counters of its own; every value comes from the kernel:

| Stage | Source |
| --- | --- |
| `cpu_ms`, `main_cpu_ms`, `background_cpu_ms` | `getrusage` for the process; the GUI thread from `thread_info` on macOS and `RUSAGE_THREAD` on Linux. `background_cpu_ms` is the difference. |
| `thread_cpu_ms.<name>` | each live thread by its system name, from `task_threads` on macOS and `/proc/self/task/*/stat` on Linux |
| `rss_end_kib`, `rss_growth_kib`, `peak_kib`, `peak_rise_kib` | resident memory and its high-water mark |
| `heap_end_kib`, `heap_growth_kib` | bytes in use from the allocator: `malloc_zone_statistics` on macOS, `mallinfo2` or `mallinfo` with glibc |
| `disk_written_bytes` | bytes written to storage: `proc_pid_rusage` on macOS, `write_bytes` of `/proc/self/io` on Linux |
| `block_writes` | `ru_oublock` from `getrusage`. Linux reports `write_bytes` in 512-byte units. When both desktop runs identify Linux, the comparison converts the byte floor to those units. Other comparisons use the count floor. |
| `write_calls`, `write_call_bytes` | write calls and their bytes to any file, pipe or socket, from `/proc/self/io`. Linux only. |

`count` in `sample` names diagnostics events to count between the two steps. `operation-start/<operation>` counts the start of one operation. The resource scenarios count `profile_transactions` (each write transaction on the profile database), `profile_checkpoints`, `native_saves` and `document_cache_saves`. The events are counted when they are emitted, so the count does not depend on the log file.

`expect` in a scenario sets an exact upper limit for a stage in every sample. Both turn scenarios expect 0 for every count: a plain page turn writes nothing. Reading history and checkpoints belong to opening, closing and other boundaries.

The comparison adds a metric `<scenario>:<stage>` for each stage. It uses the median of a time, the last value of `_end_kib` and `peak_kib`, and the mean per sample of every other amount, so one write in ten turns still shows. Two negative amounts, such as the memory that two closes free, compare by size. A change from or to zero, or across zero, has no ratio; the floor alone decides it. A growth from a negative amount counts only when the target itself reaches the floor, so memory that the system reclaimed during one base sample does not fail the gate. Counted events are exact: any change in the mean beyond the floor in `floors_count` is flagged. The CPU time of single threads stays in the raw results only, because thread names are not stable enough to compare. `eval.json` sets the bands and floors of the `resource`, `resource-memory`, `resource-io` and `resource-count` kinds.

The report starts with `Resource gate: pass` or `fail`, and its last section lists the reasons. The gate fails under any of these conditions.

- A target sample exceeds a limit in `expect`.
- The target is missing a resource scenario from the base.
- A performance process failed in either run.
- A resource metric is `slower` or `higher` than its band and floor allow.

A metric that is `faster`, `lower` or `noisy` does not fail the gate. The report summary names each noisy resource metric. Repeat the measurement with more runs before drawing a conclusion about that metric. Add `-DGATE=ON` to the comparison to make the command fail with the gate:

```sh
cmake -DRECORD_BASELINE=ON -P tools/eval/run.cmake
cmake -P tools/eval/run.cmake
cmake -DGATE=ON -P tools/eval/compare.cmake
```

To measure only the gate, add `KOBALT_PERF_FILTER=resources.` and `-DPARTS=perf` to both runs. The turn scenarios run as a pair: `KOBALT_PERF_FILTER=resources.turn` selects both. The fast check `build.eval-resource-gate` covers the gate with fixed results.

Limits of the measurement:

- Neither system counts `fsync` calls for a process without root, so the gate has no sync count.
- `disk_written_bytes` includes the diagnostics log that the performance mode writes.
- On macOS the main thread is the GUI thread of the player. Kobalt's worker threads have no names on the desktop, so most CPU time is under `unnamed` and `QThread`.
- On Linux, the CPU time of a single thread counts in clock ticks, 10 ms each, and the kernel cuts thread names to 15 characters. The process and GUI-thread times are exact.
- A Kobo kernel without task I/O accounting has no `/proc/self/io`; the I/O stages are then missing from device results.

## Validate a release on devices

One evaluation package runs the performance scenarios and then the [device checks](#device-checks). On Android, use the [ADB runner](#android-benchmarks). On Kobo, Kindle and PocketBook, follow the USB steps below. The run uses its own profile, so the settings, notes and positions of the reader stay as they are. Do this once for each supported reader.

1. Build the package from the commit that you want to release, without local changes.

   | Reader | Command |
   | --- | --- |
   | Kobo, firmware 4 | `bash cmake/kobo/build.sh qt5-eval` |
   | Kobo, firmware 5 and 6 | `bash cmake/kobo/build.sh qt6-eval` |
   | Kindle | `bash cmake/kindle/build.sh eval` |
   | PocketBook | `bash cmake/pocketbook/build.sh eval` |

2. Connect the reader over USB and install the package. The script detects the reader and picks the ZIP from the build folder. Pass `-DPACKAGE=<zip>` to select another ZIP. Before it writes to the reader, the installer checks that the ZIP contains an evaluation build for that family. On Kobo, both this script and `cmake/kobo/install-eval.cmake` also check that the Qt kit and installer match the firmware.

   If you still have results to collect, the script stops. Use `-DREPLACE=ON` to discard them. The package checks still apply. Both Kobo installers stop if the reader has a pending update. Eject the reader and let it restart before you try again.

   ```sh
   cmake -DACTION=install -DDEVICE=/Volumes/KOBOeReader -P tools/eval/device.cmake
   ```

3. Eject the reader. Let a Kobo restart, and open ★ Kobalt Benchmark in Kobalt. On a Kindle or PocketBook, start Kobalt. It opens the book itself.
4. Leave the reader awake and untouched until it shows "Validation run finished" or "Validation run failed". The notice has the number of passed, failed and skipped checks and timings, and the first failure. Tap OK.
5. Connect the reader again and collect the results. The script copies them to a new folder in `build/device-validation/` and prints a summary, which is also in `summary.txt` there. `validation-report.json` in the same folder is the one file to attach to an issue. It has the device, the firmware, the Kobalt build, every timing, and every check with its result and error. It has no book titles, account data or serial numbers.

   ```sh
   cmake -DACTION=collect -DDEVICE=/Volumes/KOBOeReader -P tools/eval/device.cmake
   ```

6. Read the `Result` line first. `PASSED` means that every scenario that ran succeeded. Read the skipped list too: a skipped check tested nothing. The timing table compares each median with the newest archived run of the same model. Pass `-DREFERENCE=<scenarios.jsonl>` to compare with another run. A higher time is a reason to look, not a failure.
7. Install the normal package again before you read. On a Kobo, also remove `.adds/kobalt/scenarios/`, `.adds/kobalt/dictionaries/validation-dictionary/`, `.adds/kobalt/diagnostics-enabled` and `kobalt-eval/`.

To run it again, you do not need to install the package again. Restart a Kobo and open the benchmark book, or start Kobalt on a Kindle or PocketBook. Collect the results first, because a new run replaces them.

The player saves the run header and each scenario name to `scenarios-running.jsonl` before it starts that scenario. It saves each result before it continues. If a write fails, the player stops and reports that it could not save the results. It removes the journal only after it saves the final results.

`STOPPED during <scenario>` means that Kobalt or the reader stopped in that scenario. For example, a Kobo stops the run when it hands storage to USB. Reconnecting storage does not resume the run. If the journal is still there at the next start, the reader shows "Validation run failed" and waits for you to decide. Collect the results, or tap Start again to replace them with a new run.

To archive the timings, see [Device benchmarks](device-benchmarks.md#check-reference-devices). The [manual checks](#what-the-checks-cannot-cover) remain for each reader.

## Device scenarios

A Kobo runs the same scenario file through the same built-in player. `bash cmake/kobo/build.sh qt5-eval` (or `qt6-eval`) builds an evaluation package, `build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip`. It is the normal package plus:

- the scenario player, compiled in;
- the benchmark book in `kobalt-eval/`, a folder that the library lists;
- the scenario file in `.adds/kobalt/scenarios/`;
- a small dictionary in `.adds/kobalt/dictionaries/validation-dictionary/`, with the two words that the scenarios look up;
- `.adds/kobalt/diagnostics-enabled`, which adds the state and session reports.

The release packages never contain these. ZIP packaging fails when a normal package has the player, its sync server, the scenario file, the benchmark book or the validation dictionary, and when an evaluation package lacks one. The Android runner uses the same content check in `cmake/check-evaluation.cmake` before installing the evaluation APK. Only books marked `"package": true` in the scenario file go into the package. The other books are not used on a Kobo, because the player cannot open them there.

Evaluation ZIPs identify the source commit and modified state in `.adds/kobalt/scenarios/build.json`. The results header records them again, along with the opened book key, the SHA-256 digest of the installed scenario file, the scratch profile flag, the result count and elapsed `duration_ms`. Each scenario has its own `duration_ms`, separate from the operation samples. An installer can set `isolated_profile` to true and supply the same random `pair_id` in both scenario files. The paired player runs only when it started with the scratch profile and the open book matches both the installed path `/mnt/onboard/kobalt-eval/kobalt-benchmark.kepub.epub` and the catalog SHA-256 digest. Opening a different book leaves the results alone.

When the scenario file exists, the player starts two seconds after the first book opens in Kobalt, once per start of the reader. The default run waits for the benchmark book. It runs the scenarios without `opt_in` and then the `check.` scenarios, so the checks cannot change the timings. A `filter`, a paired run or `"checks": false` in the scenario file leaves the checks out. The run uses the scratch profile. Without it, the player refuses every run that could select a device check, and the results are empty. It writes one line per scenario to `.adds/kobalt/diagnostics/scenarios.jsonl`, after a header line with the target, version, firmware and model. That file does not rotate, unlike the event log. A `scenario-run-end` event marks the end. `validation-report.json` next to it has the same header and results as one JSON document. The reader then shows the `success_title` or `failure_title` of the scenario file, "Validation run finished" or "Validation run failed", with the number of passed, failed and skipped checks, the number of measured, failed and skipped timings, the first failure and where to find the results over USB. A run fails when a scenario failed, when it skipped every timing or every check, or when the results could not be saved. When the run lost its reader, the next opening shows the notice.

On a Kobo, books open from the library. The player can close the first book and open it again from a copy of its opening request, but it cannot open another book. The large-book timings, large-book memory readings and footnote scenario are skipped with that reason. The dictionary scenarios use Nickel's dictionary when the Kobo has one, and the packaged dictionary otherwise. Compare their timings only between runs with the same dictionary. The player sends its presses directly to the widget under the point: Kobalt's touch filter on Qt 5 stops translating touch after it sees a synthesized mouse press in its windows.

[Validate a release on devices](#validate-a-release-on-devices) has the usual steps. The Kobo scripts below take the paths themselves:

```sh
bash cmake/kobo/build.sh qt5-eval
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -P cmake/kobo/install-eval.cmake
cmake -DDEVICE=/Volumes/KOBOeReader -DOUTPUT=<run>/device-qt5 -P cmake/kobo/collect-eval.cmake
```

Between the two commands, eject the Kobo, let it restart, open ★ Kobalt Benchmark in Kobalt and wait for the run to end. KOSync stays paused while the scenario file is on the Kobo, so the run does not read or send the reading position. Only a scenario with its own `kosync` account syncs, and only with that account. The collect script copies `scenarios.jsonl` and the event log into a run's `device-qt5` folder. `compare.cmake` then reports the device timings like the Mac ones. Device timings compare only with runs on the same model, storage and firmware.

The evaluation can also drive a device through an external runner, a program outside this repository. Pass it with `DEVICE_RUNNER` or `KOBALT_DEVICE_RUNNER`. `run.cmake` builds each target's evaluation package and calls:

```sh
<runner> run --package <Kobalt-nickel-qt5-eval.zip> --target qt5 --output <run>/device-qt5 [--keep-device <name>]
```

The runner installs the package, opens the test book in Kobalt, waits for the `scenario-run-end` event and copies `scenarios.jsonl` into the output folder. A `scenario-run-stopped` event means that an earlier run left its journal and that no run starts. It exits with zero when it wrote the file, even if a scenario failed. The comparator still reads `device.json` from runs recorded by an earlier runner.

With `-DDEVICE_FILTER=check.`, `run.cmake` adds `--filter check.` to the runner command. The runner then prepares the device as `install-eval.cmake` does with `SCENARIO_FILTER`: it writes `filter` into `.adds/kobalt/scenarios/scenarios.json`, removes an earlier `scenarios.jsonl` and `scenarios-running.jsonl`, and empties `.adds/kobalt/scenarios/profile`. A runner that can reach the device storage can call `install-eval.cmake` and `collect-eval.cmake` for this. The run records the filter in `meta.json`, and the comparison notes when two device runs used different filters. A runner cannot do the manual USB and power-off checks of [Device checks](#device-checks).

### Kindle and PocketBook benchmarks

Use the [Kindle](building.md#kindle) or [PocketBook](building.md#pocketbook) SDKs. Build the evaluation ZIP from the repository root.

| Device | Command | Local ZIP | Result on USB storage |
| --- | --- | --- | --- |
| Kindle | `bash cmake/kindle/build.sh eval` | `build/eval-device/kindle/Kobalt-kindle-eval.zip` | `kobalt/eval/scenarios.jsonl` |
| PocketBook | `bash cmake/pocketbook/build.sh eval` | `build/eval-device/pocketbook/Kobalt-pocketbook-eval.zip` | `applications/kobalt/eval/scenarios.jsonl` |

Each ZIP includes both firmware ABIs. The reader embeds the same player and scenario catalog as the Kobo evaluation package, the benchmark EPUB, the small book with notes for `panel.footnote` and `check.footnote`, and the small dictionary. A Kindle dictionary on the device comes before the packaged one. It checks the book digests before the run. The player skips scenarios that need another book.

1. Close Kobalt. Keep the normal ZIP available. Installing the evaluation ZIP replaces the normal reader.
2. Install with `tools/eval/device.cmake`, as in [Validate a release on devices](#validate-a-release-on-devices). A Kindle needs its launcher first; see [Kindle installation](kindle-install.md). Eject the device. Start Kobalt from the Kindle launcher or PocketBook Applications.
3. Leave the device awake and untouched. Kobalt uses `eval/profile`, runs the scenarios and shows the notice. It exits after you tap OK. The diagnostic log is in `eval/profile/diagnostics`.
4. Collect the results. Copy the report to the [device archive](device-benchmarks.md#check-reference-devices) and reinstall the normal package before reading. Keep the same device, firmware, profile conditions and dictionary setup for comparisons.

For a headless check of the shared player adapter, add `-DKOBALT_DEVICE_EVAL=ON` to the [Kindle native configuration](building.md#kindle), build the reader and run `ctest --preset kindle-native -R '^kindle\.benchmark$'`. Configure with `-DKOBALT_DEVICE_EVAL=OFF` to return to the normal native reader.

### Android benchmarks

Use an ARM64 Android 9 or later device or emulator in portrait. For a release, build from the clean commit and measure on the actual device. Emulator runs check that the scenarios work. Their timings do not predict reader performance.

Build with the [Android SDK](building.md#android). Have `adb` from Android SDK Platform Tools on the path or set `ANDROID_HOME`. On a physical device, enable USB debugging, connect the device and authorize this computer. Unlock the screen and leave the device connected.

```sh
bash cmake/android/build.sh eval
adb devices
cmake -DSERIAL=emulator-5554 -P cmake/android/run-eval.cmake
```

Replace `emulator-5554` with the serial from the first column of `adb devices`. The script checks and installs `build/eval-device/android/Kobalt-android-eval.apk` on that device. **Kobalt Eval** (`com.nicoverbruggen.kobalt.eval`) runs alongside Kobalt and Kobalt Dev with its own data. It opens the bundled books, runs the timings and checks with a fresh profile and a local sync server, then exits. Leave the screen alone during the run. Android controls rotation and sleep, so the player skips the rotation, landscape columns and sleep screen checks. It also skips scenarios that need books outside the package.

The script collects `validation-report.json`, `scenarios.jsonl`, diagnostics and `summary.txt` under `build/device-validation/android-<time>/device-android/`. Add `-DREFERENCE=<previous-run>/scenarios.jsonl` before `-P` to compare with a run on the same device and firmware. Check the skips. These tests do not measure physical screen refreshes.

A failed or interrupted run returns a nonzero status. If the connection drops, wait for Kobalt Eval to exit, reconnect and add `-DCOLLECT_ONLY=ON` before `-P`. The script refuses to start another run with uncollected results.

### Compare two packages on the same Kobo

Run `cmake/kobo/benchmark.cmake` and `tools/eval/compare.cmake` from the primary checkout so the raw runs and report stay in its `build/eval/` directory after worktree cleanup. Configure the `mac` or `linux` preset there first. Both source revisions must be available in its Git history. Both eval packages must include `scenarios/build.json` and support paired runs. Use the same SDK and diagnostic settings for both builds. Supply both ZIPs before installing the baseline. The installer checks the benchmark book and compares the complete workload, including scenario order, steps and sample counts. Differences confined to unselected opt-in scenarios are allowed. Both runs use the verified baseline catalog.

Build each revision in its own checkout with `bash cmake/kobo/build.sh qt5-eval` for firmware 4 or `qt6-eval` for firmware 6. Keep the two ZIPs separate. Set `BASE_ZIP` and `TARGET_ZIP` to their absolute paths. Save any earlier results before installing. Installation replaces the Kobalt package and clears the previous scenario results and scratch profile.

Pick a new pair name each time. Use the same physical Kobo and storage, charge level, light, radio state and dictionaries. Connect it over USB and install the baseline.

```sh
pair=reading-01
device=/Volumes/KOBOeReader
cmake -DPAIR="$pair" -DSIDE=base -DACTION=install -DDEVICE="$device" -DPACKAGE="$BASE_ZIP" -DTARGET_PACKAGE="$TARGET_ZIP" -P cmake/kobo/benchmark.cmake
```

Eject the Kobo, wait for the restart, open ★ Kobalt Benchmark in Kobalt and wait for the completion notice. Reconnect over USB. Collect the baseline before installing the candidate. Keep the baseline files on the Kobo until the second install.

```sh
cmake -DPAIR="$pair" -DSIDE=base -DACTION=collect -DDEVICE="$device" -P cmake/kobo/benchmark.cmake
cmake -DPAIR="$pair" -DSIDE=target -DACTION=install -DDEVICE="$device" -DPACKAGE="$TARGET_ZIP" -P cmake/kobo/benchmark.cmake
```

Repeat the eject, restart, book opening and reconnect steps. Collect and compare.

```sh
cmake -DPAIR="$pair" -DSIDE=target -DACTION=collect -DDEVICE="$device" -P cmake/kobo/benchmark.cmake
runs="build/eval/hardware/$pair"
cmake -DBASE="$runs/base" -DTARGET="$runs/target" -P tools/eval/compare.cmake
```

Each side starts with a fresh `.adds/kobalt/scenarios/profile`. A random pair ID ties the installed suite to the collected files without saving a serial number. Collection checks the package revision, model, firmware, Qt version, book, suite digest and complete ordered list of default scenarios. The host retains the package checksum and the original JSONL. It refuses to overwrite a collected side. Use a fresh pair for another independent run.

The **Device run time** table includes setup, warmups and teardown. It excludes installation, restart, the initial book opening and saving the report. **Device** compares operation samples and available resource counters. Check failures and skips before drawing conclusions. A scenario that needs another book cannot run on this host. Dictionary measurements require a dictionary. Opt-in scenarios, including those that change connectivity, need their own runs. Device timings include the behavior of the compiled ARM code. They cannot identify the cost of a specific instruction or measure battery drain.

After collecting, reinstall a normal reader package and remove the evaluation scenario file and diagnostic switch if you enabled it only for this run. Keep the reader's normal profile intact.

### Device checks

The `check.` scenarios test what the reader does, not how long it takes. A run of the evaluation package includes them, and a filter runs them alone. Each one ends as passed, failed or skipped, with a reason. Use them to see if a change works on a real Kobo.

| Scenario | Passes when |
| --- | --- |
| `check.settings.sections` | Each Settings section opens and shows one of its own options. |
| `check.restore.book-defaults` | Larger, Heavier and Wider change the book. Restore book defaults returns the text size and the weight to the defaults, and they stay after the book opens again. |
| `check.restore.appearance-defaults` | Keep in the confirmation leaves a changed option as it is. Restore returns it to the default, and the default stays after the book opens again. |
| `check.theme.typeface` | The interface uses Kalam after you choose it, the "Applying theme..." notice closes, and the first typeface comes back. |
| `check.light.panel` | Dark mode, and automatic brightness and warmth where the device has them, turn over and back in the Light panel. Skipped without a front light. |
| `check.dark-mode` | Dark mode turns on and off in Settings, the page follows, and the choice stays after the book opens again. |
| `check.rotation` | Landscape swaps the width and the height of the reader, a page turns, and portrait turns the screen back. The Mac player skips it. |
| `check.bookmarks` | Add bookmark adds one bookmark, the next page has none, the bookmark stays after the book opens again, and Remove bookmark removes it. Each change saves. |
| `check.highlights` | A held word gets a highlight, the highlight stays after the book opens again, and Remove deletes it. |
| `check.search` | Search finds a word of the book, and its result turns to that page. |
| `check.dictionary` | Holding a word opens the dictionary with an entry, and Close dismisses it. Skipped without a dictionary. |
| `check.page-turns` | Three pages forward and three back return to the same place. |
| `check.chapters` | The chapter list opens a chapter, and the book opens again at that place. |
| `check.notes` | A note on a held word is saved with its text, and Remove deletes it with its highlight. |
| `check.stats` | Stats opens, and Activity shows its overview, calendar and records. |
| `check.text-presets` | A preset changes the font, and Save adds a new one that keeps the larger text. |
| `check.header-footer` | The page uses another header and footer, also after the book opens again. |
| `check.columns` | Landscape shows two columns after you turn them on, and a page turns. Skipped where the reader cannot rotate. |
| `check.theme.icons` | Another icon style applies and stays. |
| `check.sleep-screen` | The sleep screen gallery opens, and a chosen design stays. Skipped on a PocketBook, where the firmware draws the sleep screen. |
| `check.zen-mode` | Zen mode removes the Layout tab, and holding its Leave button turns it off. |
| `check.saved-words` | A looked-up word is in the word list, opens its page, and Remove takes it out. Skipped without a dictionary. |
| `check.sync.account` | KOSync refuses a wrong password, signs in with the right one, sends the position and signs out. |
| `check.sync.positions` | A position from another reader opens the dialog, Stay here keeps the page and uploads it immediately, and the other button goes to that position. |
| `check.footnote` | A note opens over the page and closes. Skipped on a Kobo, which can only open the benchmark book. |

The two `check.sync.` scenarios use a KOSync server inside the player. It replaces the network connection of the reader, so they need no Wi-Fi and no account, and they send nothing. `tools/scenario/sync_server.h` describes it.

For firmware 4:

```sh
bash cmake/kobo/build.sh qt5-eval
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=check. -P cmake/kobo/install-eval.cmake
```

For firmware 5 and 6, use `qt6-eval` and `Kobalt-nickel-qt6-eval.zip`. Eject the Kobo, let it restart, open ★ Kobalt Benchmark in Kobalt and wait for the "Validation run finished" or "Validation run failed" notice. Then collect the results:

```sh
cmake -DDEVICE=/Volumes/KOBOeReader -DOUTPUT=build/device-checks/qt5 -P cmake/kobo/collect-eval.cmake
```

The collect script prints one line for each check scenario, with `pass`, `FAIL` or `skip` and the reason, and then the two manual checks below. In `scenarios.jsonl`, a check scenario has `"kind": "check"` and a `checks` list. Each entry has the name of the check, `pass`, and the `actual` and `expected` values. A check fails when its value does not match within its time limit, when a step fails, or when the main thread is blocked during the check (a `main-thread-blocked` event). After a failure, the scenario still runs its `teardown` to undo its changes. When that fails too, the result has a `cleanup` field with the reason.

The checks change settings, bookmarks and highlights. While a run includes them, Kobalt reads and writes the scratch profile `.adds/kobalt/scenarios/profile` instead of the reader's own profile, and empties it at each start of the reader. This holds for every filter that matches a check, such as `check` or a list that names one. If Kobalt cannot create the scratch profile, or if the scenario file changed after Kobalt loaded, nothing in the run plays, not even its timings. Automatic brightness and warmth belong to the reader, so the front light check puts them back, also after a failure. Kobalt chooses the profile when it loads, so the choice changes only after a restart. To use your own profile again, install a normal package and remove `.adds/kobalt/scenarios/`, and restart the Kobo. The scratch profile does not cover Nickel: Kobalt still reports the reading position of the benchmark book to Nickel.

The timings `settings.dark-mode`, `settings.text-size` and `reflow.font-size` also use the scratch profile because they save settings. A filter that selects any of them puts the whole run on that profile.

The checks take no samples and run after the timings. On the Mac, `ctest --preset mac -R desktop.deviceChecks` from the repository root runs the same checks through the same player, with a test dictionary and a test front light. It skips `check.rotation` and `check.columns`, because the desktop window does not turn.

#### USB and power-off saves

Kobalt saves the open book with a time limit when you connect USB or power off. The player cannot connect a cable or press the power button, so these two checks are manual. Kobalt saves for them only while a book is open in it. Opening a book after a restart starts a new run, so each check has its own order:

1. For the USB check, leave the benchmark book open when the run ends. Connect the Kobo to the computer, choose Connect and collect the results.
2. For the power-off check, leave the book open when the run ends and turn the Kobo off. Turn it on, do not open a book, then connect it and collect the results.

The collect script reads the event log after the last `scenario-run-end` event and writes the outcomes to `manual-checks.json`. If the run stopped, both saves are `not checked`.

| Check | Passes on | Fails on |
| --- | --- | --- |
| USB connect save | `usb-release-complete` | `usb-save-deadline`, or `usb-release-start` without `usb-release-complete` |
| Power-off save | `shutdown-save-complete` | `shutdown-save-deadline`, or `shutdown-save-start` without `shutdown-save-complete` |

A check is "not checked" when the log has neither event, for example when no book was open. `compare.cmake` lists the check scenarios and these two saves under "Device checks", and a failed save is a failed part.

#### What the checks cannot cover

- The player sends presses straight to the widget under the point, so Kobalt's touch filter and gestures such as the light swipe and two-finger taps stay untested.
- Automatic rotation from the motion sensor needs a person to turn the device. `check.rotation` covers the rotation that Kobalt asks for.
- The checks read the reader's state and its controls. They do not see the front light hardware, e-ink refresh quality or pixel details such as press feedback.
- Search text goes straight into the search field, so the on-screen keyboard stays untested.
- On a Kobo, the player can only open the benchmark book again. Footnotes, links and other books stay manual there.
- The Library and the way back to it. The player stays in the book.
- Real sleep and wake, the look of the sleep screen, USB and the power button.
- A real KOSync server, its certificate and Wi-Fi. The Kobo store needs a network and an account. See [Wi-Fi off and first open](#wi-fi-off-and-first-open) and [Page turns during a Nickel sync](#page-turns-during-a-nickel-sync).

#### Writing a check

A check scenario has `"kind": "check"` and `"opt_in": true`. It runs once and takes no `sample`. Most checks start with a `setup` that closes and opens the benchmark book, so each one starts from the same screen. These steps add to the ones in [Mac performance scenarios](#mac-performance-scenarios):

| Step | Does |
| --- | --- |
| `{"remember": "start"}` | Keeps the reader's state under a name. The state has the fields of the state report, such as `font_pixels`, `bookmark_count`, `highlight_count`, `dark_mode` and `viewport_width`. With `widget` and `property`, it keeps one property of a control instead. |
| `{"expect": "font_pixels", "above": "start"}` | Compares a state value, found by a dotted path such as `display_settings.dark_mode`. `is` and `is_not` compare with a value. `same_as`, `not_as`, `above` and `below` compare with a remembered one, at the same path or at `field`. `by` asks for an exact difference. The step waits until the comparison holds, at most `timeout` milliseconds (5000 by default), and records it under its `check` name. |
| `{"widget": "settingsDarkMode", "property": "checked", "is": true}` | Compares a property of a control in the same way. `property` is `checked` by default. |
| `{"reveal": "settingsDarkMode"}` | Pages the Settings options until the control can be pressed. `next` and `previous` name the buttons of another pager. |
| `{"type": "word", "into": "searchQuery"}` | Puts text into a field. |
| `{"press": "settingsZenLeave", "ms": 4000}` | Keeps a control pressed for that time. |
| `{"widget": "automaticWarmth", "restore": "warmth"}` | Presses a toggle when it is not as a `remember` step kept it. For `teardown`. |
| `{"sync_server": "start"}` | Starts the KOSync server of the player. The account is `kobalt-check` with the password `kobalt-check-password`. `other-device` makes the last position come from another reader, and `stop` ends the server. `start` and `stop` close the open book first, so open it again after them. While the server runs, the state has `sync_server.uploads` and `sync_server.refused`. |
| `{"choose": "Kalam", "in": "settingsFontChoices"}` | Presses the option with this label in a list, paging with `next` and `previous`. With `keep`, it first keeps the label of the checked option, and a later `"choose": "@name"` returns to it. |

Any step runs only `if` a control shows, or `unless` it shows. `needs` can also list `light`, `rotation` and `sleep-screens`; a host without them skips the scenario.

### Reading benchmark on any book

The opt-in `reading.` scenarios measure reading on a book of your choice, not on the benchmark book. They use the book entry `opened` in the scenario file, which is marked `"current": true`: it stands for whichever book is open when the run starts. Copy a book to the Kobo, install the package with the filter, restart, and open that book in Kobalt:

```sh
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=reading. -DCHAPTER_VARIANTS=ON -P cmake/kobo/install-eval.cmake
```

The run then needs no further input. It ends with the usual notice.

- `reading.open` closes the book and opens it again cold. The player removes the parsed-book cache and the closed book that Kobalt keeps in memory, so the opening parses and lays out the book again.
- `reading.turn.paced` turns pages and waits after each turn until the engine is idle, as a reader who reads the page does.
- `reading.turn.fast` turns pages without that wait.
- `reading.memory` reports the memory after those turns.

With `-DCHAPTER_VARIANTS=ON`, every scenario runs twice: first with the book opened as a whole, then in chapter mode. Each result has a `variant` field, `whole-book` or `chapter`, and the same word at the end of its identifier. The first scenario of the list must open the book again, as `reading.open` does, because the choice applies when a book opens. Without the option the scenarios run once, in the mode that the device is set to.

The turn scenarios start at the page where the book opens and read forward, so use a book with enough pages after that position: each one turns 120 pages, and with the variants the run turns 480 pages in all. Add `-DREPEAT_SCALE=0.25` for a quarter of that.

### Jump within a long chapter

Choose a test EPUB with at least four visible entries on the first page of its table of contents. The second entry must point near the start of a long XHTML file and the fourth must point far into the same file. Use the same book and layout for both builds.

Copy the book to the Kobo and install the evaluation package with this filter. After the restart, open the test book first.

```sh
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=long-chapter.jump -P cmake/kobo/install-eval.cmake
```

The player uses a scratch profile and Fast rendering. For each of three samples, it selects the second entry, closes the book and reopens it with empty caches. It times only the jump from pressing the fourth entry until the contents panel closes and the reader is idle. The sample fails if the reading position does not change.

### Wi-Fi off and first open

The opt-in `kosync.wifi-off` scenario measures how long Nickel's Wi-Fi shutdown blocks the main thread after a KOSync sync that Kobalt started. It needs a device with a saved Wi-Fi network. The scenario closes the open book, then sets an in-memory KOSync account that syncs every page, at most once a second (`interval_ms`), and may turn on Wi-Fi. Its server address is on the device itself, where nothing listens (`https://127.0.0.1:9`). Each sample first turns Wi-Fi off, because a connection that is already up is not one that Kobalt turned on. It then waits 1.5 seconds and turns a page. Kobalt then turns Wi-Fi on for the sync, the request is refused at once (a periodic sync makes one attempt), and Kobalt turns Wi-Fi off again. The sample is the `main-thread-wait` of that `wifi-off`. Kobalt's KOSync request stays on the device, and the saved KOSync account is neither used nor changed. Nickel's own connection checks still run while Wi-Fi is on. The scenario needs a host that can turn Wi-Fi off through Nickel, so the Mac player skips it. A sync that succeeded would report a storage error, because the scenario account is never saved; with this server address, no sync succeeds.

Find the last `reader-shown` before `scenario-run-start`. This first opening after installation includes the bundled asset check. On supported firmware 4 devices, Smart Wi-Fi power saving can turn Wi-Fi off after the page paints and one second without input. Automatic KOSync is paused during a scenario run. Check for a `wifi-power-saver` event with `moment` set to `open` and `turned_off` set to true. Its `wifi-off` wait must follow `reader-shown` and have no allowance. Keep that wait separate from the KOSync samples.

On firmware 4, check Smart Wi-Fi power saving in Settings › System › Power Savings before installing the evaluation package. It defaults to on. Checking it after the restart would mean opening a book, and any opening starts the run: with another book the run is skipped, and with the benchmark book it starts before Wi-Fi is on.

Add `-DREPEAT_SCALE=0.2` to the install command for one sample instead of five, when the run only has to show that the scenario works.

For firmware 4:

```sh
bash cmake/kobo/build.sh qt5-eval
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=kosync.wifi-off -P cmake/kobo/install-eval.cmake
```

For firmware 5 and 6:

```sh
bash cmake/kobo/build.sh qt6-eval
cmake -DPACKAGE=build/kobo-qt6-eval/Kobalt-nickel-qt6-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=kosync.wifi-off -P cmake/kobo/install-eval.cmake
```

Then:

1. Eject the Kobo and let it restart.
2. Turn Bluetooth off in Nickel. With Bluetooth on, the saver leaves Wi-Fi on and the scenario cannot measure.
3. Turn Wi-Fi on and wait until it is connected. If Nickel starts a sync, wait until it ends: the saver leaves Wi-Fi on while Nickel syncs.
4. Within a minute, open ★ Kobalt Benchmark in Kobalt. Nickel turns idle Wi-Fi off after about two minutes, and then the saver has nothing to measure. This must be the first book opened after the restart. The saver turns Wi-Fi off, and the run takes about four minutes.
5. Collect the results with `collect-eval.cmake` as above, into `<run>/device-qt5` or `<run>/device-qt6`.

`scenarios.jsonl` holds the five KOSync samples. If a sample fails with "no kosync-network-finished event", Wi-Fi was already on when the page turned, or it did not connect within KOSync's ten-second limit. "No main-thread-wait event" means Kobalt connected but did not turn Wi-Fi off.

### Page turns during a Nickel sync

The opt-in `native-sync.page-turn` scenario checks if a page turn waits for Nickel during a sync. On each page turn, Kobalt reports the page to Nickel on the main thread. Kobalt no longer saves Nickel's pending reading events itself when a book opens or closes; Nickel saves them on its own schedule, as for its own reader.

Each sample starts Nickel's own sync, as the sync button in Nickel's status bar does. On firmware 4.46.23836 and 6.0.279225 that is `N3SyncManager::sync()`. Kobalt looks up this function at run time. If the firmware does not have it, the step fails with that reason. The sample then closes the benchmark book, opens it again and turns five pages forward without a pause. The sample is the time from when the reopened book is ready until the fifth page has painted. It includes any time that the main thread waited between the turns. Its stages are each turn's `elapsed_ms` (`turn1_ms` to `turn5_ms`) and the time until Nickel's sync ended (`sync_ms`, checked every 100 ms). The stages of one sample are at the same position in each list. Each sample waits for its sync to end. Then the scenario turns five pages back, so each sample starts at the same page. The event log has `native-sync-start` and `native-sync-end` around each sync, with the turns between them, so it shows whether the sync was still running during the turns. `native-sync-start` also has `call_ms`, the time that the call to Nickel took on the main thread.

The scenario contacts the store, so it needs a Kobo that is signed in to a Kobo account. Do not use sideload mode: there Nickel ignores page events, so a turn cannot wait for the save. Nickel turns Wi-Fi on for the sync if it is off. A sample takes about as long as one Nickel sync.

For firmware 4:

```sh
bash cmake/kobo/build.sh qt5-eval
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=native-sync.page-turn -P cmake/kobo/install-eval.cmake
```

For firmware 5 and 6, use `qt6-eval` and `Kobalt-nickel-qt6-eval.zip`. Then eject the Kobo, let it restart, open ★ Kobalt Benchmark in Kobalt and wait for the run to end. Collect the results with `collect-eval.cmake`.

If a sample fails with "Nickel did not start a sync", Nickel refused the sync, for example because the battery is low. "No operation-end event" means that Kobalt did not save Nickel's events for one of the two sessions, for example because Nickel's storage was not available.

## Device reference

`tools/eval/devices/` keeps benchmark runs from real devices as a reference across devices. [Device benchmarks](device-benchmarks.md) explains the files and compares the devices.

## Sleep persistence benchmark

The optional `sleep.close` scenarios compare book exit with the stock screen, the current page and the cover. They use production persistence: lossless level-1 PNGs for pages and native-cover references when available. Each mode has one warmup and three measured trials. The setup selects Chapter 1 and turns forward once, so Page measures text instead of the opening cover. In-memory mode overrides never change saved preferences. Covers must finish decoding before a sample; a missing cover fails the case instead of measuring a fallback page.

Build and install the firmware 4 evaluation package with the filter:

```sh
bash cmake/kobo/build.sh qt5-eval
cmake -DPACKAGE=build/kobo-qt5-eval/Kobalt-nickel-qt5-eval.zip -DDEVICE=/Volumes/KOBOeReader -DSCENARIO_FILTER=sleep.close -P cmake/kobo/install-eval.cmake
```

Use the actual device mount path. Eject, restart and open ★ Kobalt Benchmark as described above. Collect results with the normal `collect-eval.cmake` command. These scenarios do not run without a filter. The desktop player skips them because it has no Nickel sleep persistence path.

Each trial samples the real `book-close` event, then drains the pending save before reopening. `persistence_kind` distinguishes a cover `reference` from a `png`. Details retain PNG `encode_write_ms`, atomic `commit_ms`, file `bytes`, synchronous `prepare_ms` and `invalidate_ms`, and the remaining `drain_ms` after close. Preparation takes the identity and timestamp from Nickel’s selected volume before the worker saves the image. Worker timings overlap book exit; do not add them to the exit time. A missing or failed custom-screen save fails the trial. Stock has no image write. Home sleep reads Nickel’s current selection from memory.

PNG details record the selected codec API and argument. Production uses zlib level 1: modern Qt takes compression argument 11, while Qt 5.2 takes quality 89. Both are lossless. The benchmark does not override compression or write separate test images.

Results retain warmup and measured trials, including failures, in `details`. Warmups are excluded from timing samples. Compare the same device and firmware, and repeat with reversed scenario order to check drift. Test slower SD-backed devices separately before generalizing from eMMC.

From the repository root, run the focused native checks:

```sh
cmake --build --preset mac --target kobalt-sleep-persistence-tests kobalt-scenario-sleep-tests
ctest --preset mac -R '^platform.(sleep-persistence|scenario-sleep)$'
```

## Evaluate a candidate

CI does not run the sanitizer checks, so run them for every candidate that you compare against the previous beta: `KOBALT_NATIVE_SANITIZE=1 bash tools/ci/native-tests.sh` from the repository root, or the Mac `mac-sanitize` preset from [Desktop memory checks](validation.md#desktop-memory-checks). On the development Mac, the `mac-sanitize` test run takes about 6 minutes after the build. Record the result with the report.

Read `report.md` from the top and decide:

1. A failed part at the top of the report, a newly failing test or a failed sanitizer run blocks the release until it is explained. A removed test needs a reason in the commits. So does a failed resource gate.
2. Each changed screenshot is explained by a commit, or it is listed as unexplained. Inspect the crops in `screens/`.
3. Each `slower` or `faster` metric is checked against `touched_by` and the commit messages. An intended speed-up or an accepted cost is expected. A change that no commit explains is unexpected.
4. A comparability warning, or a `noisy` verdict on a metric that matters, means measure again with more `RUNS`.
5. State the verdict as ready, not ready or needs review, with the reasons.

Never re-record the baseline to make a report pass.

Linux uses the same evaluation scripts. They select the host’s `linux` or `mac` presets, build directories and galleries automatically. Configure the corresponding desktop preset first, or pass `QT_PREFIX` for a prepared native Qt SDK. Linux records kernel, architecture, hostname, core count and initial load; power state is recorded as unknown. Keep evaluation baselines on the same host and Qt SDK.

Resource scenarios drain earlier diagnostic events before sampling and collect subsequent events in memory. They restore the previous file logging policy when each scenario ends. The raw result records `diagnostic_file_writes: false`. Older resource runs with logging enabled include its disk traffic. Other evaluation scenarios use the normal logging durability policy. Older captures that disabled diagnostic-log sync are not directly comparable for storage traffic; record that policy difference when comparing them.
