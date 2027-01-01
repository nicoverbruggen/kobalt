# Performance and evaluation checks

Label `evaluation`. Build `mac-tests`, then run `ctest --preset mac -L evaluation` from the repository root. `ctest --preset mac -N -L evaluation` lists its tests.

These checks cover the performance-mode timing events, the release-evaluation result formats, the evaluation lock and the scenario player's sleep, KOSync, Wi-Fi and check steps and its resource samples. `desktop.deviceChecks` runs the `check.` scenarios of the scenario file through the player and fails on a failed check; see [Device checks](../release-evaluation.md#device-checks). `desktop.scenarioJournal` checks that a run that stopped names its last scenario, also in its report. `desktop.scenarioClosing` checks that a closing host ends the run without false failures. `build.deviceValidation` installs and collects a run for each USB storage family in temporary folders and checks the printed summary. `build.androidEvaluation` uses a stand-in for ADB to check collection of completed, failed and interrupted runs. It checks that collection leaves a running app and existing output alone. Use the [Android runner](../release-evaluation.md#android-benchmarks) to exercise the APK itself. `build.evaluationContent` checks that a normal package with evaluation parts fails, and an evaluation package without them too. `platform.scenario-sleep` runs the scenario player with a controlled host. Rendering-mode checks use a headless window. [Release evaluation](../release-evaluation.md) describes the comparison workflow. A fresh opening needs a cache-removal callback. A separate cache-removal step requires the host to report that the book is closed. The application keeps processing events while the writer removes disposable caches. If removal fails, the scenario fails before the cold opening starts.

## Performance and release evaluation

The fast checks `build.eval-workflow`, `build.eval-reading` and `build.eval-report` exercise the [evaluation workflow](../release-evaluation.md) with local fixtures. These checks cover orchestration, reading evidence and verdicts. They do not measure performance or need a connected reader.

`kobalt-desktop-tests --perf FILE` measures text layout and drawing, book opening and closing, page turns, panel openings, a text-size reflow and memory use in the production desktop window. `cmake --build --preset mac-perf` runs it from the RelWithDebInfo directory. The `panel-open` diagnostics events time each panel from its input to its first finished paint, and `reader-shown` and `book-close` time book opening and closing in stages. [Release evaluation](../release-evaluation.md) records tests, screenshots and these timings for a baseline and a candidate, and it reports the differences. The fast check `build.eval-resource-gate` gives the comparator fixed results and checks that the [resource gate](../release-evaluation.md#resource-gate) passes, fails on one profile write in one page turn, fails on a CPU time beyond its band and fails when a resource scenario is missing.

Set `KOBALT_LAYOUT_TIMINGS=1` for the alternate-layout executable to run an engine micro-measurement with the EPUB path supplied as its argument. It reports loading once and then separate cold and reused layout and visible-page paint samples for each viewport. The probe uses the production model and evicts the alternate snapshot before each cold sample. The `font-size-cold` samples use distinct font sizes so that shaping caches from the original size cannot hide setup work. Reused samples report their full layouts in `formats`, so a missed reuse shows as 1. Set `KOBALT_LAYOUT_SETTINGS` to a JSON object of saved settings for every opening, for example `{"two_columns_landscape":true,"hanging_punctuation":true}`. Set `KOBALT_LAYOUT_DISK_CACHE=1` as well to prepare the existing disk document cache before sampling; its one-time save has its own timing. The probe then saves the landscape layout and reports five `landscape-cached-open` samples, with the opening time, the full layouts and whether the book came from the cache. Use the headless test launcher for isolated temporary state. This is not an end-to-end rotation scenario or a device benchmark.

`KOBALT_FAST_SHAPING=0` forces normal shaping; `1` forces fast shaping. An unset value selects fast shaping for a whole book with at least 250,000 loaded text characters, and for a chapter slice whose layout reaches at least 60,000 characters. The bounded count excludes images and compressed archive size. Compare overrides with the same source revision, book, font and rendering mode. `resourceStats` reports `fast_shaping` and the capped `shaping_text_characters` count.

## Paired reading sessions

The [evaluation workflow](../release-evaluation.md) links the same driver to each exported revision's desktop window. The quick profile reads Trevelyan’s Type Tester in Hybrid. The other profiles exercise Accurate, Fast and Hybrid with that KEPUB, the verified Gutenberg editions of Alice and Moby-Dick, and EPUB and FictionBook editions of the Grimm tales from the gallery’s pinned German source. A missing or mismatched book leaves its cases incomplete.

Each journey uses an isolated profile. In the longer books, a full journey turns twenty pages before adjusting the font size, line spacing and margins. Each adjustment must keep the previous opening passage visible. The driver saves a bookmark through the UI and highlights the first word through the reading session. The reader reopens the book, locates a word and saves a different page before exiting.

Each revision resumes its own profile in a new process. The candidate also resumes a copy of the baseline profile and follows its bookmark. The checks compare the highlighted text even when revisions use different position formats. When only the candidate supports FictionBook, it runs that journey and restart independently. Losing support for a baseline format fails the candidate.

`reading/results.json` lists the scenarios and links to the captures. Each case directory contains `steps.json` and `run.log` for each process. The comparison hashes the rendered page body so changing progress estimates in the footer do not affect the verdict. The full screenshots retain that context. A pixel difference between revisions needs review. The return and upgrade checks assess the saved state independently.

## Measuring

Use `KOBALT_PERF_FILTER=loading.large. cmake -DPARTS=perf -DRUNS=3 -P tools/eval/run.cmake` for fresh War and Peace openings. Each scenario selects its own rendering mode, Accurate or Hybrid. Both record the production `reader-shown` event. The Hybrid scenario also measures from the third page turn until the whole document is ready, including idle scheduling. This timer is separate from first-page readiness. Fresh openings discard application caches; they do not flush the operating system's file cache. The desktop opener supplies no document-cache path, so ordinary desktop reopening does not prove a disk-cache hit. Test disk reopening through `openResources` and require a cache hit.

Use `KOBALT_PERF_FILTER=memory.large. cmake -DPARTS=perf -DRUNS=3 -P tools/eval/run.cmake` to measure resident memory while War and Peace is open. It records total process memory and the increase from before the first book opened. Compare baseline and candidate with the same filter. Use `book.` and `page.` in separate runs to compare opening and page-turn timings.

For large tables of contents, run `KOBALT_PERF_FILTER=toc. cmake -DPARTS=perf -DRUNS=3 -P tools/eval/run.cmake` from the repository root. The opt-in scenarios generate 1,024- and 10,000-song EPUBs locally. They measure cached opening, chapter-panel opening, paging, a row jump and resident memory through the production reader. Engine probes measure initial TOC/index construction and repeated title, progress and current-chapter lookups. Each lookup sample averages 1,000 iterations. Use the same filter and repetition count for baseline and candidate; memory includes earlier scenarios in the process. These host measurements do not establish physical Kobo responsiveness.

Measure with `/usr/bin/time -p` around the commands above. Report the first build of restored targets separately from an unchanged build. A dependency recipe or patch change selects a new dependency set; application-only changes reuse it. A new worktree takes its set from the shared [dependency cache](../building.md#dependency-cache) when another worktree already built it, so its first build compiles only application objects. Do not compare different test inventories or SDKs as a measured speedup. Linux uses the same native targets and cleanup launcher through the `linux` presets; see [Linux builds](../building.md#linux). Keep host and Qt version consistent when comparing timings or image checksums.

## Measured Mac loop

Measured locally with Qt 6.11.3 and two build/test workers, using the existing dependency cache. These are development measurements, not cold SDK or dependency build times. The table identifies earlier measurements where the workload has since changed.

| Operation | Elapsed | Scope |
| --- | --- | --- |
| Unchanged fast test build | 0.04 s | Current native targets already compiled |
| UI source edit and fast-lane rebuild | 1.64 s | One UI file compiled, desktop test executable linked |
| Fast checks | 9.12 s | Fast lane |
| Earlier integration checks | 36.19 s | Before additional engine coverage |
| Earlier full native suite | 70.32 s | Before lifecycle restoration |
| Previous full native suite | 135.76 s | Overlapped the Qt5 application build |
| Full native suite | 141.13 s | Includes the selected UI, platform and literary regressions |
| Unchanged full test build | 0.04 s | Existing application, dependency and test objects reused |
| Initial shared UI test build | 8.03 s | New test source and executable; existing reader objects reused |
| Earlier lifecycle checks | 46.35 s | Before additional annotation and paint coverage |
| Lifecycle test source rebuild | 4.31 s | Only the new test executable rebuilt; application objects and position codec reused |
| Restored engine checks | 15.84 s | Reader, document cache, publisher markup, local reader and document word count |
| Screenshot repeat | 15.62 s | PNGs, gallery and manifest, using corrected Type Tester |
| App relink from current objects | 0.21 s | Interactive app linked; no window opened |
| Qt5 build and package | 121.50 s | Prepared kobuild SDK and existing application dependencies |
| Qt5 unchanged rebuild | 1.55 s | Same SDK and dependency cache; no application recompilation |

The touch-rotation regression failed on the reported Clara HD firmware before the fix and passed afterward. Moving the document-cache matrix into its own check reduced the reader process from a borderline 20-second deadline to about 13 seconds without changing the limits. The earlier engine-restoration build took 28.43 seconds with existing application objects and dependencies; it compiled test sources and refreshed build metadata rather than rebuilding the engine or Qt. A stalled nested child was killed and reaped in 20.85 seconds, and its temporary profile was removed.

Three consecutive screenshot runs with the corrected Type Tester fixture, fixed bookmark dates and fixed dictionary free space produced identical manifests and image checksums. About captures change with the source commit.

The Qt5 package passed ZIP integrity checks and contains the ARM32 library at `usr/local/Kobo/imageformats/libkobalt.so` in `KoboRoot.tgz`. The prepared SDK prints a CMake developer warning for `COPY_ONLY` in its resource macro; this did not prevent compilation or packaging. This check does not run the package on a device or establish firmware compatibility. Neither the Mac nor the Qt5 validation rebuilt Qt.

`desktop.fastLocateText` checks that a scenario can hold a word in another chapter when Fast rendering gives the search hit an estimated book page.

The device report check holds the writer busy while the reader submits the results. It checks the saved JSON lines, the completion on the reader thread and the failure notice input when the destination cannot be written.
