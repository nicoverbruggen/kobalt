# Working on Kobalt

Read [Building](doc/building.md) before running a build. Numbered packages and their `build-*.json` release metadata use the shared first-parent commit count in `cmake/source-info.cmake`. Keep changes scoped, and keep these instructions current in the same change as tooling updates. Do not restore retired runners wholesale.

Flag suboptimal approaches before extending them: duplicated build logic, application-side SDK workarounds, dependence on an old worktree, unnecessary rebuilds and unclear ownership. Explain the issue and propose a simpler approach.

## Solution quality

- Prefer elegant, simple solutions with a small blast radius. Fix the problem in the layer that owns it.
- Before building a non-trivial change, compare at least two approaches by cost, blast radius and performance. Reusing existing code is not enough reason on its own.
- Avoid duplicate work: reuse what exists, and do not build the same thing twice in different places.
- Keep the Kobo Qt 5 and Qt 6 adapters separate, including startup. Implement and validate fixes independently in `src/hosts/kobo/nickel-qt5/` and `src/hosts/kobo/nickel-qt6/`. Duplication is intentional. Never propose or introduce cross-dependencies, shared adapter logic, templates or version switches. The [source checks](doc/validation.md#source-checks) catch direct references and known switch patterns. Never add exceptions to `tools/checks/adapter-switches.allow`.
- Keep performance in mind, especially on e-ink devices.
- Stop and rethink when fixes pile up. If a fix causes a new problem, or a second round of fixes lands in another layer or platform, step back, re-check the design, and tell the user before continuing.
- Do not hide symptoms with host-specific workarounds or timing tricks.

## Repository and doc map

| Path | Owns |
| --- | --- |
| `src/app/` | `kobalt_app` owns the application shell, reader window, library shell, about and messages |
| `src/model/` | `kobalt_model` links Qt Core and exposes chapter and header values, page turn options, native progress values, sleep settings and logical word counting |
| `src/settings/` | `kobalt_settings` validates preferences, typography, header layouts and presets with Qt Core |
| `src/reading/` | `kobalt_reading` owns the session, book appearance, progress, bookmarks, highlights, activity, presets, sleep status selection |
| `src/engine/` | `kobalt_engine` wraps the worker thread and the adapter to Blaze (Kobalt's CREngine fork) |
| `src/publication/` | `kobalt_publication` owns EPUB opening, resources, page estimates, image policy |
| `src/render/` | `kobalt_render` links Qt Gui and owns page painting, refresh regions, highlights, bookmarks, tap zones, sleep frames |
| `src/storage/` | `kobalt_storage` owns the profile SQLite database, JSON stores, record writer, caches, annotation export |
| `src/ui/` | `kobalt_ui` owns shared controls, dialogs, input handling, theme styling |
| `src/library/`, `src/dictionaries/`, `src/sync/` | `kobalt_library` for the Kobalt Library, `kobalt_dictionaries` for StarDict lookup, `kobalt_sync` for KOSync transport and scheduling |
| `src/platform/` | `kobalt_platform` owns headless services. Only widget callers include the Qt Widgets helpers in `src/platform/api/`. Keep rendering in `kobalt_render`. |
| `src/assets/` | `kobalt_assets` loads fonts and assets |
| `src/support/` | `kobalt_support` links Qt Core and owns screen density, page labels, diagnostics and the main-thread guard |
| `cmake/targets/` | Product definitions selected by the root CMake project |
| `src/hosts/` | Runtime adapters and resources for desktop, Kobo, Android, Kindle and PocketBook. `shared/` contains ReaderLifecycleController, the Library shell and the canvas. List host implementations built into `kobalt_platform` in `src/platform/host_sources.cmake`. |
| `cmake/` | Shared build logic, scripts, packaging and toolchains |
| `platforms/` | Dependency setup and Kobo compatibility entry points, including the Qt toolchain files |
| `tools/` | Developer launcher, source checks, CI, scenario player, evaluation and screen review |
| `tests/` | Desktop test registration, area labels, build checks, fixtures and test suites. Keep Android and Kindle checks under `tests/integration/android/` and `tests/integration/kindle/`. |
| `assets/` | Shared asset inputs, staged into each platform output |
| `dependencies/` | Pinned third-party URLs, checksums, patches and CMake recipes |

Read only the doc relevant to your task:

| Topic | Doc |
| --- | --- |
| Builds, presets, SDKs, formatting | [doc/building.md](doc/building.md) |
| Reader behavior by feature area | [doc/reader.md](doc/reader.md), then only the matching `doc/reader/<area>.md` |
| Tests, area labels, fixtures, guards | [doc/validation.md](doc/validation.md), then only the matching `doc/validation/<area>.md` |
| Storage schemas and cache policy | [doc/storage.md](doc/storage.md), then only the matching `doc/storage/<area>.md` |
| Rendering engine and Hybrid rules | [doc/engines.md](doc/engines.md) |
| Nickel's window, view stack, controllers and backing store | [doc/nickel-views.md](doc/nickel-views.md) |
| Kobo refresh alignment and dithering | Check the final ioctl after Nickel [combines and splits dirty regions](doc/nickel-views.md#compositing). |
| UI review workflow | [doc/screen-review.md](doc/screen-review.md) |
| UI copy and `assets/en.strings` wording | [doc/ui-copy.md](doc/ui-copy.md) |
| Benchmarks and release evaluation | [doc/release-evaluation.md](doc/release-evaluation.md), [doc/device-benchmarks.md](doc/device-benchmarks.md) |
| Writing and maintaining docs | [doc/documentation.md](doc/documentation.md) |

## Build ownership

- Before a local build, check for the ignored [`.env`](doc/building.md#ota-urls) in the public checkout or its main worktree. If it is missing, copy `.env.example` to `.env` in the main checkout. For official Kobo packages and Android releases, ask the user to confirm any proposed OTA URLs before filling missing, blank or `NULL` fields. If the correct URLs are unavailable, ask the user to enter them directly in `.env`. For forks, tell the user to leave both fields blank if they have no OTA service. The sample's `NULL` values also disable OTA on forks.
- Use CMake and presets only. Do not add Python tooling or an internal build-support framework. Stage runtime bundles inside each platform output, and never read runtime assets from another checkout.
- When bundled fonts or Blaze face inspection change, refresh the [font metadata reference](doc/building.md#fonts) and run `platform.font-sources`.
- Prepared SDKs belong to `kobuild`. Use the native `kobuild` v1.0.0-rc.2 SDK by default for supported builds locally and in CI. Never switch compilers because the SDK, font table or test runner is missing. Pin the release by tag, source commit and archive SHA-256 in `cmake/install-kobuild.cmake`. Change all of them together. Follow [Building](doc/building.md#prepare-build-dependencies) for setup and container fallbacks. Never compile Qt or any Qt module in Kobalt; fix missing SDK components in `kobuild`. Pin fallback images by digest in `cmake/sdk-image.sh` and document their release tags in [Building](doc/building.md). Application dependencies such as CREngine stay application inputs, separate from Qt SDK production. Pin the source tag and matching runtime ZIP when updating Amaron or Libron.
- Keep the [universal Android APK](doc/building.md#android) compatible with the existing Android feed. Check both ABI inventories before and after signing. Update the ARMv7 archive pins with the prepared Android SDK.
- The Kindle ZIP combines the runtimes from the pinned hard-float and soft-float kobuild SDKs. Keep Kindle platform code under `src/hosts/kindle/` and use the shared reader and Library. Follow [Building](doc/building.md#kindle) for headless validation and device deployment.
- PocketBook uses the shared reader and Library with an InkView platform plugin. Build both firmware ABIs with the prepared soft-float and Rockchip SDKs and package them together as described in [Building](doc/building.md#pocketbook).
- PocketBook and Kindle OTA are optional. Keep the shared updater in `src/hosts/shared/updates/`. On Kindle, select the runtime under the supervisor lock and run the existing preflight before stopping stock services. Configure the HTTPS release feed for both ABIs as described in [OTA URLs](doc/building.md#ota-urls). Preserve the original launchers and profile during updates. Keep the Kindle supervisor lock and USB hold across an app restart. Only the installed selector can authorize fallback before profile migration. Keep the optional local trial CA scoped to reader update requests. Never publish trial builds.
- The desktop app is a local development and test tool. Desktop builds use an existing native Qt 6.11+ SDK; a Kobo cross SDK cannot replace it. They default to sensorless manual orientation (`KOBALT_DESKTOP_SENSORS` enables the real sensor adapter). Keep desktop builds and galleries local. Do not add desktop release packages or extra desktop CI jobs unless requested.
- Compiled third-party dependencies and downloads live in the shared dependency cache, `build/dependency-cache/` in the main checkout, keyed by content. It belongs to no worktree. The screen-review runner also shares exact baseline builds in `build/shared-build-cache/` in the main checkout. Candidate builds and review data stay in each worktree's `build/`, and release evaluation exports use their own cache. Never edit, move or partly delete a published cache entry; change a pin, recipe or patch to produce a new key. See [Dependency cache](doc/building.md#dependency-cache).
- Use the recipe digest from `dependencies/cache.cmake` for compiled dependency caches. Compare the Linux build’s generated font table with `assets/fonts/bundled_font_data.inc` before starting test shards. Device jobs use the checked-in table after validation and verify its digest independently. Native Kobo CI must reuse the adapter test build directory for packaging. Keep the SDK compiler environment when enabling `ccache`. CI runs the full native suite in the pinned Linux image (`tools/ci/native-tests.sh`) alongside platform compilation. Compile the native suite once alongside the release helper checks. Start all three test shards with the builder’s plan after both jobs pass. Keep the longest tests first on each runner. Keep Android signing and draft releases gated on the native suite. Use runner signing only with JDK 21 and Build Tools matching the unsigned build’s SDK digest. Keep the pinned image fallback and the same verification on both paths. Verify both ABIs before releasing either universal ZIP. CI does not run the sanitizer preset; run it when a release candidate is compared against the previous beta ([Evaluate a candidate](doc/release-evaluation.md#evaluate-a-candidate)). Branch CI runs representative variants. Tagged CI and release approval require `KOBALT_TEST_ALL_VARIANTS=1`, recorded separately.
- Use the same pinned native SDK for Kobo adapter tests and packages on every CI branch and tag. Direct Kobo builds and branch, nightly and interim CI enable verbose diagnostics by default. Other tags disable them. `KOBALT_VERBOSE_DIAGNOSTICS=OFF` selects release logging for a direct build. `qt5-diagnostic` and `qt6-diagnostic` always enable verbose diagnostics and use the regular reader without the scenario player. See [page-turn diagnostics](doc/validation/diagnostics.md#page-turn-diagnostics).
- The developer launcher (`./start.sh`) keeps its sources and presets under `tools/launcher/`. Its actions delegate to the existing platform presets, Kobo build script and scenario player. Startup checks must explain missing dependencies in the terminal, keep Docker optional for desktop work, and never install tools or pull images automatically. Keep visible scenarios separate from headless assertions, and preserve run-owned cleanup.
- [Nightly staging](doc/building.md#stage-a-nightly) is a separate, optional release tool. Check one clean revision and its verified package. Never upload without explicit authorization. Only the web administrator can approve an upload or activate a channel. Keep [emergency distribution](doc/building.md#emergency-distribution) separate. Run `node --test tools/ota/stage.test.mjs` after staging changes.
- The optional [Kobo OTA trial server](doc/building.md#local-kobo-ota-trial) serves one local ZIP. Keep Node.js out of the Kobo build and run the server test with the standalone updater checks.

## The page turn is sacred

While the user can turn a page or interact with the reader, **the main thread must never write storage or wait for another thread**. This includes Nickel's database, profile and preference saves, diagnostic logs, sleep snapshots and synchronous calls to the profile writer. Queue such work on a worker thread and report results back to the main thread. A slow SD card or a busy Nickel database must never delay the next tap.

- Block the main thread only where no input can arrive (sleep, USB export, closing, power-off, host checkpoint), marked with `mainthread::AllowBlocking` and a reason. Never use it to silence a reading-path violation; remove existing exceptions rather than add to them ([Main-thread guard](doc/validation.md#main-thread-guard)).
- Every operation that writes storage or waits for another thread must call `mainthread::blocking()` (`src/support/main_thread.h`), including a new storage helper or a new firmware call. Native tests run with `KOBALT_STRICT_MAIN_THREAD=1` (use `=trace` for call stacks); Kobo logs `main-thread-blocked`.
- Run `cmake -P tools/checks/source-checks.cmake` after changes touching includes in `src/model/` or `src/support/`, UI storage access, `AllowBlocking`, `reader_*` names, short timers, `reading/` headers, file writes in `src/storage/`, fixed waits in tests or shared Kobo code. Use `ui::WidgetTheme` for local themes and native keyboard colors. Only its Qt bridge may name those properties directly. Any change to an allowlist in `tools/checks/` is a decision for the user: ask and wait.

## Validation, screenshots and evaluation

Run desktop CMake and CTest commands from the repository root. Update affected tests when behavior changes and run them before handoff.

| Loop | Command |
| --- | --- |
| Routine UI checks | `cmake --build --preset mac-light-tests && ctest --preset mac-light` |
| Area check | `cmake --build --preset mac-tests && ctest --preset mac -L <area>` |
| Group checks | `-L model`, `-L lifecycle`, `-L '^ui$'` (anchored to exclude `build`), `-L platform`, `-L corpus` |
| Full native suite (record or reevaluate) | `cmake -DPRESET=mac -P cmake/validation-record.cmake` (from repo root) |
| Full Mac suite, paired Linux checks and both Kobo SDKs | `bash tools/ci/validate.sh` from the repository root. Add `mac linux kobo` for both full native suites. |
| Quick Kobo Qt 5.2 compile check (local integration) | `cmake -DSDK=qt5 -P cmake/kobo/syntax.cmake` (see [changed files](doc/building.md#kobo-syntax-check) for focused checks) |
| Quick native tests (local integration) | `cmake --build --preset mac-fast-tests && ctest --preset mac-fast` |
| Full Kobo SDK compile, link and Pewter checks (nightly, release or final validation on `develop` or `main`) | `cmake --build --preset mac-kobo-checks` |

- When the user requests `ai-loop`, build the affected targets and run focused tests and applicable source checks before the first snapshot. Between rounds, test the fixes and affected callers. If integration was requested, run the remaining integration checks after both reviewers approve the final snapshot. Reuse passing results that still cover the final changes.
- For pagination changes, vary [synthetic layout structures](doc/validation/layout.md#synthetic-pagination-cases) before sweeping sizes and positions.
- For local integration, require a passing Qt 5 syntax check, quick native tests, and targeted tests for the affected features. Use the full Kobo SDK checks when validating integrated changes on `develop` or `main` for a nightly or release build. Follow [Release evaluation](doc/release-evaluation.md) when a performance comparison is needed.
- When a run needs more than one of the full native, Linux and Kobo checks, use `tools/ci/validate.sh` rather than running them one after another. Run performance comparisons alone on an idle machine.
- Validate incrementally. Assess only what changed since the last validated build and reuse applicable results; do not rerun the full suite for minor edits. Small spacing or styling changes may need only a build and visual inspection. Do not delay an explicitly requested deployment with redundant validation. The light lane does not replace full release validation. State which checks ran, were reused or were skipped. Use the [validation guard](doc/validation.md#validation-guard) to reevaluate compatible native evidence. Check functional outcomes, reported violations and missing coverage separately. Use `KOBALT_REVALIDATE=1` only when a rerun is genuinely needed and explain why.
- **Changes during full validation or evaluation.** If implementation changes are requested mid-round, pause before starting more expensive checks unless the fix is clearly isolated and cannot affect the remaining results. Keep completed results, build directories and artifacts. The original request stays active while paused.
  - For an isolated fix, finish the existing round and validate the fix and affected callers separately.
  - For a significant change or uncertain impact, use focused checks until the implementation settles. Then reassess coverage and resume automatically, starting a new round if needed. Reuse unaffected results and rerun invalidated checks. A revision change alone does not justify a full restart.
  - Record which revision and local changes each result covers. Preserve all required CI and release checks, including any that must run on the final candidate.
- Native tests run through `cmake/desktop/run-test.cmake` with Fusion style and isolated temporary profiles. Await asynchronous UI completion before sending the next action, and target exposed paper when dismissing panels. Use a condition or an injected clock. The [source checks](doc/validation.md#source-checks) reject fixed waits of 100 ms or more. Keep public validation independent of private runtime services. Do not restore the old test-host application or scroll-only canvas. Public Nickel compatibility checks are deferred until the user chooses an approach.
- When a Kobo adapter change alters what Kobalt asks Nickel to do, update `tests/pewter/` and its tests in the same change ([Pewter](doc/validation/kobo.md#pewter-the-fake-nickel)). Ordinary Mac builds stay independent of Docker and Kobo checks.
- Use the checked-in Trevelyan's Type Tester fixture for general reading checks and synthetic books for focused regressions. Preserve the pinned international and Gutenberg fixtures and their scenes ([Native validation](doc/validation.md#book-fixtures)). When adding a UI screen that needs screenshot coverage, add its scene in `tests/support/screenshot_gallery.h`, and in `primaryScreens` in `tests/integration/desktop/main.cpp` if it is in `primaryViews`, in the same change. A screen in `primaryScreens` also needs a capture in a full-gallery case. For targeted view fixes, use `KOBALT_GALLERY_SCENE` (`build/screenshots/mac-scenes/`) rather than regenerating the full gallery, and keep unrelated captures and review feedback. Keep device frames in the HTML viewer only and preserve filenames and checksums in `manifest.json`.
- For an unattended paired assessment, use `./start.sh evaluate --base <revision> --target <revision> --jobs N` ([Unified evaluation](doc/release-evaluation.md#unified-evaluation)). Choose N from the available cores, memory and current load within any host limits. After an interruption, check the documented resume points before repeating desktop work. Check the bundle’s `summary.json` and open `index.html`. Use `--profile release` with an explicitly chosen runner or collected device pair for hardware evidence. Never treat a partial desktop run as release approval. Keep evaluation-only fixture overrides in separate export caches.
- For individual release evaluation steps and performance, use `tools/eval/run.cmake` and `compare.cmake` (`-DGATE=ON` for the resource gate); see [Release evaluation](doc/release-evaluation.md). To check whether a change makes the core reading paths slower or faster, use `cmake -DBASE=<revision> -P tools/eval/quick.cmake` ([Core performance suite](doc/release-evaluation.md#core-performance-suite)). Keep eval scripts thin and put end-to-end performance scenarios only in `tools/eval/scenarios.json`, never as C++ test code. The scenario player ships only in test and eval packages, never in release packages. Keep `DEVICE_RUNNER` generic: everything must also work without a private runner. Never re-record a baseline to make a report pass. Before every release, run `KOBALT_PERF_FILTER=resources. cmake -DPROFILE=release -DPARTS=perf -P tools/eval/run.cmake` on baseline and candidate with the same diagnostic file policy, and compare with `-DGATE=ON`. Use the same `KOBALT_PERF_CPUS` list for Linux performance comparisons. Performance runs hold a cross-worktree lock. Kobo containers use at most `KOBALT_DOCKER_CPUS`. Do not lower the priority of native tests or evaluation.
- For Kindle and PocketBook reference runs, use the [evaluation packages](doc/release-evaluation.md#kindle-and-pocketbook-benchmarks). For Android, use the [ADB runner](doc/release-evaluation.md#android-benchmarks) with an explicit serial. Keep the player, catalog and book out of release packages.
- Before planning reference device runs, check [benchmark status](doc/device-benchmarks.md#check-reference-devices) with `cmake -P tools/eval/device-status.cmake`.
- For paired Kobo performance runs, follow [Compare two packages on the same Kobo](doc/release-evaluation.md#compare-two-packages-on-the-same-kobo). Build each eval package in its own checkout. Run installation, collection and comparison from the primary checkout with absolute paths to both packages. Collect the baseline before installing the candidate. Keep both raw runs and the comparison under the primary checkout’s `build/eval/` so removing a feature worktree preserves the evidence.
- For first book and reopen timings on desktop, use the [first opening comparison](doc/release-evaluation.md#mac-performance-scenarios). Run each first opening in a fresh process.
- Never record fixed test, case, assertion or screenshot totals in documentation or these instructions (`ctest --preset mac -N` gives the current inventory). Keep meaningful fixture sizes, limits and measured durations.

## UI integration and review

- When the user asks for a Mac or Linux version, assume they want to test it. Build and launch the app from the current worktree unless they ask for a build only. After a requested change, rebuild, quit the running copy from that worktree, and launch the updated app. The original request covers the initial launch and these relaunches. If the user asks to keep the current build running until they say it is ready, wait for their go-ahead before replacing it. Visible UI tests still require separate confirmation.

- Before editing UI, trace the closest existing control or screen: its construction, shared styling, metrics and later presentation adjustments, not just its widget class. Preserve existing typography, caption/value alignment, padding, dividers and interaction unless a change is requested. Use established preview content when suitable.
- New layout controls must use understandable units and visibly demonstrate the setting in their preview.
- Share an early screenshot (entry point and opened state) for new or substantially redesigned controls before broad polishing or gallery generation.
- Before declaring UI complete, compare it directly with the closest existing example: actual font, size, alignment and spacing. Passing tests and generating screenshots do not establish visual consistency. When reviewers are requested, give them these comparisons and require findings or explicit verification for both the surrounding screen and the new control.
- Before adding or editing any string in `assets/en.strings`, read [UI copy](doc/ui-copy.md). List every new or changed user-facing string in your handoff summary so the user can review the wording.
- Review visible UI changes through [Screen review](doc/screen-review.md): capture the unmodified base first with `tools/review/baseline.cmake`, then iterate with `round`, `serve`, `notes`, `reply` and `ask`, and send the user the link. Only the user supplies review notes. Respect questions, accepted behavior and explicitly deferred ideas in the feedback. Keep review data in `build/review/` and stop the server when done.

## Execution and cleanup

- Use sanitizers for bug fixing and regression tests. For a crash or suspected lifetime error, follow [Desktop memory checks](doc/validation.md#desktop-memory-checks). Reproduce the ordinary reader action with a local fixture, fix the cause and repeat the same check. A desktop pass does not validate a Kobo package.
- Run native Qt commands outside the agent sandbox on the development Mac, because the sandbox can hide CPU capabilities that headless Qt tools need. Container commands need engine socket access. Do not open a visible app or run visible UI tests without authorization. Prefer native headless checks while editing, then Kobo and Android last.
- Kobo storage IO is expensive. Devices use eMMC or slower SD cards; measure storage-bound work such as syncs and saves on both, and judge changes by the slower one.
- Stop and reap run-owned helper processes, temporary containers and scratch profiles on exit or failure. Preserve the user's app state, active runs, SDKs and incremental caches, and keep unresolved failure evidence. Remove build and scratch outputs with `cmake -DPATHS="<path1>;<path2>" -P cmake/cleanup.cmake`, never with `rm -rf` on a variable path. It removes only paths inside the worktree's `build/` (outside `build/dependency-cache/` and `build/shared-build-cache/`) or an agent scratch folder, and fails when it refuses a path.

## Blaze and hyphenation licenses

- Publish Blaze contributions under [CREngine’s GNU GPL terms](src/engine/blaze/README.TXT). Use `GPL-2.0-or-later` for new Blaze code as described in the [project license guidance](README.md#license). Preserve the license and copyright notices of inherited files and third-party code and data.
- Prefer hyphenation patterns with documented terms compatible with their intended use. Verify permission for the exact edition, including conversion, compilation and redistribution as applicable. Record the source, authors and terms in [the pattern notices](assets/notices/Hyphenation-patterns).
- Flag any licensing uncertainty or exception directly to Nico before including the affected code or data. Identify the file, source, applicable wording and permission needed.

## Storage, caches and documentation

- Read [Storage compatibility](doc/storage.md) before changing settings, book state, bookmarks, annotations, caches, backup tools or test database inspection. Never open the live exclusive profile through an external SQLite connection. Keep saved reading data separate from disposable caches. Never tie format versions to release names. Compatible optional fields keep the current version with explicit defaults, and edits preserve supported optional fields. Incompatible saved-data changes require a version bump, a migration that keeps user data, and regression tests. Never overwrite or delete unsupported or damaged saved data; profile preparation moves it into `backups/`. Do not assume older builds keep unknown fields.
- When a feature compares file identity across opens, check what happens if the inode changes. Linux FAT can assign a new inode to an unchanged file after the last descriptor closes and the kernel evicts the inode. Never use an inode as a persistent book ID. If correctness depends on a stable inode, keep a descriptor open for the required lifetime and still check the path for replacement. Test an unchanged file after cache eviction and an identical replacement at the same path. Run forced cache eviction only in a disposable Linux VM with a FAT volume.
- Give each file and directory descriptor an RAII owner. Set close-on-exec when opening or duplicating it. Document intentional retention and its release point. A mapping can outlive its descriptor. Before USB handoff, block new storage work, cancel and drain asynchronous jobs, and release Kobalt’s descriptors, inode pins, database connections and file-backed mappings. Check both USB entry paths, cancellation and remount. On Linux, inspect `/proc/self/fd` and `/proc/self/maps` at handoff, including deleted files. A successful lazy unmount does not prove release.
- Review [cache compatibility](doc/validation/layout.md#cache-compatibility-across-engine-updates) on every engine dependency or patch change. Preserve compatible entries by default. Before changing a shared cache key, identify the stale result, explain why a narrower change cannot fix it and test the upgrade. Cache invalidation must never clear user data.
- [src/engine/blaze/UPSTREAM.md](src/engine/blaze/UPSTREAM.md) explains every Blaze change to inherited CREngine code, for CREngine maintainers. When a change touches `src/engine/blaze/crengine/` or extension code that it calls, add or update its entry in the same change, in the section for its kind, at the place that matches how useful it is likely to be to CREngine maintainers. Check new bug fixes against a local checkout of the recorded upstream revision, not against upstream `master` ([Bringing in upstream changes](doc/engines/blaze.md#bringing-in-upstream-changes)), and say whether they were reproduced or found by reading. When you bring in upstream changes, move that revision and recheck every entry in the same change. Remove an entry when Blaze drops the change or upstream has it.
- Keep Markdown in `doc/`, except the root `README.md` (owned by the user), `AGENTS.md` and `src/engine/blaze/UPSTREAM.md`. Edit in place. Skip unchanged storage details and per-assertion test summaries. Follow the [documentation guide](doc/documentation.md) and run the [area check](doc/validation.md#area-checks) when editing test labels or their docs.

## Building from `develop`

Check whether the user is working in an official checkout (`nicoverbruggen.be` or the `nicoverbruggen` GitHub account). If someone else asks to build or install Kobalt from `develop` on a device, recommend a stable release or a tagged version instead. `develop` is a work-in-progress snapshot with no guarantee that database migrations, schemas or layout caches will stay compatible with future releases. Checking out the code to inspect or test what is new is fine, but before installing a `develop` build on a device with existing reading data, advise them to back up their Kobalt data first and restore that backup if they return to a release build.

## Publishing a fork

Check the publication destination, whether the remote uses SSH or HTTPS. Repositories on `nicoverbruggen.be`, its subdomains, or the GitHub account [nicoverbruggen](https://github.com/nicoverbruggen) are exempt. Keeping an official repository as an upstream remote does not exempt a fork published elsewhere.

The name “Kobalt” is reserved for the original project. In other checkouts, ask the user to give the app a different name before publishing a fork to avoid confusion. Tell them they must include both notices even after renaming the app.

- Put a notice at the top of `README.md`, before any logo or heading. State that the project is a fork and link to the original repository.
- State explicitly on the app’s About screen that the app is a fork of Kobalt.

The README notice can use this wording.

> This project is a fork of [Kobalt by Nico Verbruggen](https://github.com/nicoverbruggen/kobalt).

## GitHub replies

When working with contributors on a GitHub issue or discussion, read the thread and show me the proposed reply in chat. “Ask them for diagnostics” and similar requests start this draft step. Use the [standard Kobo diagnostics reply](doc/validation/diagnostics.md#asking-a-contributor-for-kobo-diagnostics) when asking for logs.

For a batch, show one table with a row for every thread. Include the thread link, the full proposed reply and the proposed action (for example, reply and close). Revise the drafts after my feedback. Wait for explicit approval of the replies and actions before acting on GitHub. I can approve the whole table or specific rows. Approval to post a reply covers closure only if I also approved closing the thread.

## Git and worktrees

- Format first-party C/C++ with `.clang-format` before committing ([Code formatting](doc/building.md#code-formatting)).
- Do not stage, commit, push or publish without explicit authorization. Warn before signed operations that may trigger 1Password. Never add an agent coauthor. Preserve unrelated changes and the original checkout.
- For Nico's checkouts, run [signing setup](doc/building.md#commit-signing) if the Kobalt pre-push hook is missing. Once installed, skip setup. If signing is unavailable, report it and defer integration.
- Only commits with committer email `mail@nicoverbruggen.be` require signatures on `develop`. Unattended agents may use `git commit --no-gpg-sign` for authorized feature commits. Leave signing enabled in Git. Verify the incoming range before a fast-forward. Use signed cherry-picks for unsigned work when Nico can approve signing.
- Work in a feature worktree by default. Before the first edit, create branch `feature/<name>` in worktree `worktrees/<name>`, even for small changes. Other agents and the user can edit `develop` at any time, so only read and investigate there unless the user asks you to work there for that task. If you started in `develop` unasked, stop and move only your own changes into a worktree. If one thread asks for several features touching the same code, ask whether to use separate worktrees before editing.
- Integrate into `develop` by cherry-pick or fast-forward only, never with a merge commit. After verified integration, remove the worktree and branch unless asked to keep them. Before removal, check that the worktree has no uncommitted changes, that all intended changes are integrated, and that needed test evidence is preserved.
- A commit message is one imperative subject line with no body. Use lowercase release-stage words (`alpha`, `beta`) in it; `RC` may stay uppercase.
