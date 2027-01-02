# Building Kobalt

Application code lives in `src/`. Host adapters and resources live in `src/hosts/`. Shared assets live in root `assets/`. Pinned third-party source URLs, checksums, patches and CMake recipes live in `dependencies/`. Shared build scripts, packaging and toolchains live in `cmake/`. The root CMake project selects a product from `cmake/targets/`. Product presets select the toolchain and set `KOBALT_TARGET` to `desktop` (the default), `kobo`, `android`, `kindle` or `pocketbook`. Generated files and incremental application objects stay under ignored `build/` in this worktree. Compiled third-party dependencies and their downloads live in the shared [dependency cache](#dependency-cache), which belongs to no worktree.

Keep the two Qt toolchain files under `platforms/kobo/toolchains/`. Existing Kobo build directories refer to those paths. The shared dependency cache key includes each toolchain file’s path and contents.

Each shared module declares its target in `src/<module>/CMakeLists.txt`. Add sources there and list direct dependencies in `target_link_libraries`. The [source checks](validation.md#source-checks) enforce the allowed include graph in `tools/checks/modules.cmake`. List each dependency before its consumers.

The model, support and settings targets use Qt Core. The reader can open a book, query the engine and render pages without Qt Widgets. The app and UI targets supply widget objects to each product. The host chooses the loopback and image implementations and links the Blaze archive after the engine adapter. The Kobo syntax check uses the complete source list for each SDK.

Android and desktop builds precompile common Qt headers for `kobalt_app` and `kobalt_ui`. Linux also precompiles headers for the desktop, reader lifecycle, reader UI and UI test executables. To check that sources include their own dependencies, configure with `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON`. This setting applies to both Android ABIs. Set it back to `OFF` to re-enable precompiled headers.

Run `cmake --list-presets=all` at the repository root to list product presets. Run product presets from the repository root. The launcher has its own presets in `tools/launcher/`. Changing the CMake source directory requires a fresh build directory. Keep the shared dependency cache.

Install CMake 3.22 or later on the build host. The Kobo and Android launchers also use it to read source provenance before building the package.

Create the [local build settings file](#ota-urls) before your first build.

Application builds do not use Python, compile Qt or read prepared libraries or assets from another checkout. Worktrees share the dependency cache. [Screen review](screen-review.md#before-and-after) also shares builds of the unmodified base. Configuration selects the dependency set for the compiler and SDK. When the cache does not have that set yet, configuration downloads the selected third-party archives, verifies their SHA-256 checksums and compiles the libraries before it continues. Exported source bundles use their local `application/upstream/` archives instead. Missing or changed bundled archives fail configuration without a network fallback, also when the cache already has the set. For another local archive directory, set the CMake `KOBALT_SOURCE_ARCHIVES` path. Network access is required for uncached sources and Android Gradle packages.

## Commit signing

This rule applies only to commits with the committer email `mail@nicoverbruggen.be`. Git records the author and committer separately. The person who pushes can be different from both.

On each machine Nico uses, configure Git signing and signature verification, enable `commit.gpgSign`, then run `bash tools/git/install-hooks.sh` from the checkout. The installer copies [the pre-push hook](../tools/git/pre-push) into the clone's Git directory. Linked worktrees share it. Skip setup once installed. If you already use a different hook or a custom hooks directory, the installer leaves it alone. Arrange for both checks to read the full pre-push input before publishing.

Unattended work can use `--no-gpg-sign` on feature branches. Wait for Nico to unlock the machine or approve 1Password before integration. Before a fast-forward, run `bash tools/git/pre-push --check develop <feature-branch>`. If a signature cannot be verified, check the local trust configuration. For unsigned commits, use authorized `git cherry-pick -S` on `develop`. Sign direct commits on `develop` too.

The hook checks the commits entering the remote `develop` branch. It leaves other branches alone. Use a full clone when creating `develop` on a remote. A shallow clone can only check the history it has. Run `bash tools/git/test.sh` to test setup and local pushes without a signing key.

## Prepare build dependencies

### Native SDK

Use [kobuild v1.0.0-rc.2](https://github.com/nicoverbruggen/kobuild/releases/tag/v1.0.0-rc.2) on Apple Silicon or on Linux x86-64 or ARM64. Install the [Mac](#mac) or [Linux](#linux) desktop prerequisites for the font generator. Linux needs glibc 2.38 or newer, libstdc++, zlib, PCRE2-16, binutils and GNU tar. The Mac archive includes GNU tar. Use a checkout without spaces on a filesystem that supports hard links.

```sh
bash platforms/prepare-dependencies.sh
bash cmake/kobo/build.sh qt5
bash cmake/kobo/build.sh qt6
bash cmake/kindle/build.sh
bash cmake/pocketbook/build.sh
```

When upgrading from RC1, rerun native setup and use a fresh build directory so cached compiler settings cannot retain the old header order. Replace the withdrawn kobuild 1.0.0 SDK as well. A Kobo Qt 5 package built with that SDK crashed Nickel on firmware 4. The build scripts treat that SDK as missing.

Setup checks the host archive's SHA-256 against `cmake/install-kobuild.cmake` before extraction. Set `KOBUILD_ARCHIVE` to a downloaded host tar to use the same check offline. The installer checks `current/version` and `current/commit` against the pins after installation and before reusing a cached SDK. If the installed files disagree with the archive stamp, run setup with a fresh `KOBUILD_HOME`. The default is `build/reader-sdk/`. To share the SDK, use the same dedicated absolute path without spaces for setup and builds.

Setup also prepares library sources and generates the font table. It uses the desktop build's Qt when available. Set `CMAKE_PREFIX_PATH` to the Qt prefix to select it explicitly. The default setup is the same as `--native`. Native builds update the table incrementally when fonts or generator inputs change.

The launcher and platform scripts use the native SDK by default for Kobo, Kindle, PocketBook and Android debug and evaluation builds. The outputs stay under `build/kobuild/<target>/` and use the same [local exports](#local-package-exports). If the SDK is missing or out of date, repeat setup. Select `KOBALT_BUILD_BACKEND=container` for the older SDKs. In `auto` mode, an explicit Android, Kindle or PocketBook image override also selects that image. `CONTAINER_ENGINE` alone selects a runtime, never a compiler. Use `KOBALT_BUILD_BACKEND=native` to ignore target image overrides.

Native Kobo packages default to verbose diagnostics. With `KOBALT_VERBOSE_DIAGNOSTICS=OFF`, native packages use `build/kobuild/release/<target>/`. Native Kobo evaluation builds use `build/eval-device/native/<target>/` and copy the checked ZIP to the usual [Kobo](#kobo) evaluation directory. Kobo OTA fixture builds use the same SDK. Adapter tests run with `qemu-arm`, an explicit `KOBUILD_ARM_RUNNER` or a trusted ARMv7 `KOBUILD_ARM_KERNEL` with `qemu-system-arm` and `cpio`. Without any of these, the pinned Kobo image runs QEMU offline with read-only mounts of the source and native SDK. Prepare the image first. Cross-checkout checks retain the older image path for compatibility.

For Android debug builds, set `JAVA_HOME` to JDK 21, `ANDROID_HOME` to the Android SDK and `QT_HOST_PATH` to Qt 6.11.3. Install Android platform 36, Build Tools 36.0.0 and NDK 27.2.12479018. Run `bash platforms/prepare-dependencies.sh --native-android` to prepare the SDK and the ARM64 Qt kit, then `bash cmake/android/build.sh`. Android release builds and signing use the prepared image.

The [Kindle and PocketBook evaluation commands](release-evaluation.md#kindle-and-pocketbook-benchmarks) also use the prepared native SDK. They build both ABIs under `build/eval-device/native/` and share the dependency cache with regular builds. Both backends write the evaluation ZIPs to `build/eval-device/<platform>/`.

### Container SDKs

The fallback images come from kobuild v0.7.0 and the PocketBook Rockchip image from v0.8.0. The v1.0.0-rc.2 release supplies native archives.

From this checkout, run `bash platforms/prepare-dependencies.sh --container` to pull the pinned Kobo Qt 5, Kobo Qt 6, Android, Linux desktop, Kindle and PocketBook SDK images. Start Docker first, or set `CONTAINER_ENGINE=podman` to use Podman. The script prints the target count and streams the engine’s layer progress. It then verifies and caches the pinned library and runtime font archives in the shared [dependency cache](#dependency-cache). Rerun it after an interruption or a pin change. Cached layers and verified archives can be reused. The first build still compiles libraries for its target. Android Gradle downloads and device validation fixtures are separate.

## Developer launcher

Run `./start.sh` from the repository root to build and open the small Qt Widgets developer launcher on Linux or Mac. It needs only a native Qt 6.11+ Core/Gui/Widgets SDK, CMake, Ninja and the native compiler; it does not configure or compile the reader just to open the launcher. It reuses the desktop build’s selected Qt SDK when available. For initial SDK selection, use `./start.sh -DCMAKE_PREFIX_PATH=/path/to/qt`. Startup prints platform-specific setup instructions for missing tools, an outdated CMake or missing Qt. `./start.sh --check` performs the dependency and Qt configuration checks without building or opening the GUI. The launcher checks the local native Kobo SDK first. For container builds it checks Docker and the pinned Kobo SDK images with bounded, read-only probes. Missing Docker, daemon/socket access or SDK images produce instructions while desktop actions remain available. Nothing is installed or pulled automatically. Ordinary repeated launches reuse the launcher’s incremental build under `build/launcher-linux/` or `build/launcher-mac/`.

The buttons configure and incrementally build the desktop app before opening it, build and verify the Qt 5 or Qt 6 Kobo package through the existing prepared-image script, build and run the full headless CTest suite, or build and watch the existing autonomous UI scenarios in a desktop window. The visible mode uses `kobalt-desktop-tests --watch` and `tools/eval/scenarios.json`; it is not the full headless assertion suite and records no performance timings. It prepares the pinned large-book fixture when needed. Tests keep their own profiles and never drive the user’s running reader.

The launcher shows command output and exit status, runs one job at a time per worktree, and retains its latest job log under the launcher output directory. Stop or closing the launcher cancels its active process group and removes only that run’s temporary profiles. The Kobo and Android build scripts each remove their own container, including on interruption. When you stop a Kobo build, the launcher waits for its build script to finish container cleanup. If removal fails, the script keeps the container ID for recovery. A desktop app opened by the launcher remains open independently. Kobo buttons use the same SDK selection as the command line. The launcher never installs SDKs or pulls images.

To validate the launcher without opening a window, run `cmake --preset linux`, `cmake --build --preset linux`, then `ctest --preset linux` from `tools/launcher/`. Substitute `mac` on Mac. These checks cover action selection, command failure, cancellation, temporary-profile cleanup and Kobo container ownership.

## Mac

Use an installed native Qt 6.11 or newer Qt 6 SDK with Core, Gui, Widgets, Network, Test, GuiPrivate, Sql and its bundled libpng headers and archive. CMake 3.22 or later, Ninja, the Xcode command-line tools, make, patch, Perl and pkg-config must be available. The headless tests also use the system `zip` executable to create an offline EPUB fixture. The desktop project supports macOS and Linux.

Run these commands from the repository root:

```sh
cmake --preset mac -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"
cmake --build --preset mac
```

The selected SDK stays in the CMake cache. Use a fresh output directory when changing SDKs, or clear cached Qt package paths with `'-UQt6*'` while selecting the new SDK. The build rejects mixed Qt component paths.

`KOBALT_ACTIVITY_CALENDAR_COLORS` is a shared CMake option and defaults to `ON`. On color displays, the Activity calendar shades follow the reader's accent color. Configure with `-DKOBALT_ACTIVITY_CALENDAR_COLORS=OFF` and rebuild to use grayscale shading on every display.

Use `--screen` on Mac or Linux to launch into a specific view. Start the path with `library` or `reader`, followed by slash-separated QWidget object names. Kobalt presses each intermediate control and leaves the last widget visible. A reader path opens the checked-in Type Tester by default. Pass an EPUB path as a positional argument to use another book. For example, run these from the repository root on macOS:

```sh
build/desktop-mac/Kobalt.app/Contents/MacOS/Kobalt --screen library/libraryMore/libraryMoreSettings/settingsAbout/aboutVersion
build/desktop-mac/Kobalt.app/Contents/MacOS/Kobalt --screen reader/readingPage/readingMenuSettings/settingsAbout/aboutVersion
```

The app is `build/desktop-mac/Kobalt.app`. Open it manually for an interactive session. The build renders the app icon from `assets/logos/kobalt-platform-mac.svg` with the reader's SVG library and packs it with `iconutil`. It starts in a normal 800 × 1136 window with the six-inch reader preset at 300 DPI. The status bar sizes the e-reader and phone previews. **Automatic** fits the device to the window. The slider sets a fixed size from 25% to 200% of the device's real size on the display, and the window scrolls when the device does not fit. The controls do not change while the window resizes: in Automatic the slider keeps the fixed size that turning Automatic off applies, and its percentage is greyed. Moving the slider turns Automatic off. **View → Show Status Bar** hides it. The text size picker sets the interface text size that Large Print sets on Kobo and the system font size sets on Android: 100% or 125%, the largest interface text. A size chosen in Settings overrides it. Text grows and controls keep their size. The Library and the reader use the same size. A new size applies at once. An open book gets a new reader window at the same place: the engine keeps the book loaded, so it is not read again. The old page stays on screen until the new window is ready, and an open panel closes. While the reader saves or exits, the new size waits for the next opening. On Android, a system font size changed in Settings applies the same way when Kobalt returns to the foreground. With either e-reader preset selected, the pointer is a 24-point translucent black circle over the device and the space around it. The toolbar and the status bar keep the normal pointer. It darkens while pressed. Fill window keeps the normal pointer. Building does not launch a window. Native Qt commands must run outside the agent sandbox on the development Mac, including headless builds.

A build from a linked Git worktree is a variant named after the worktree's folder. For example, the worktree `worktrees/library` builds Kobalt (library). A variant has its own bundle identifier and its own profile under `~/Library/Application Support/Kobalt/Kobalt-<variant>/`, so it runs beside the regular app and other variants without sharing settings, reading positions or the library. A variant does not register as an EPUB viewer, so Finder's Open With lists only the regular app. Open books in a variant from its library, with Command-O or by dropping a file onto the window. The configure step prints the app name and bundle identifier. Pass `-DKOBALT_MAC_VARIANT=name` to choose another name, or `-DKOBALT_MAC_VARIANT=` to build the regular app from a worktree. The main checkout builds the regular app.

### Linked worktree setup

From the linked worktree root, with Qt on `CMAKE_PREFIX_PATH`, run the following in the shell you use for Kobo builds. Git lists the main checkout first. This reuses its [native SDK](#native-sdk) unless you already set `KOBUILD_HOME` to a custom installation.

```sh
main_checkout=$(git worktree list --porcelain | sed -n '1s/^worktree //p')
export KOBUILD_HOME="${KOBUILD_HOME:-$main_checkout/build/reader-sdk}"
cmake --preset mac
```

Repeat the export and its `main_checkout` assignment in each new shell. The [Kobo syntax check](#kobo-syntax-check) needs the regular `mac` configuration in this worktree even if you already configured `mac-sanitize`.

For focused sanitizer runs, build the desktop test host alongside any regression executable it launches. For example, `engine.document-cache` uses both targets below.

```sh
cmake --preset mac-sanitize
cmake --build --preset mac-sanitize --target kobalt-desktop-tests kobalt-document-cache-tests
ctest --test-dir build/desktop-mac-sanitize -R '^engine\.document-cache$' --output-on-failure
```

After changes to fonts, assets or cache policy, repeat the build and test commands in the same build directory so the host and its runtime assets stay in sync.

### Kobo compatibility checks

Run `cmake --build --preset mac-kobo-checks` from the repository root to check both Kobo SDKs. This optional target builds the Kobo adapter tests with both SDKs and runs them against the firmware Qt libraries. Native tests use `build/kobuild/tests/qt5/` and `build/kobuild/tests/qt6/`. Both paths link the mod library. With `KOBALT_VERBOSE_DIAGNOSTICS=OFF`, the native check uses `build/kobuild/release/tests/<target>/`. For test coverage, see [Pewter](validation/kobo.md#pewter-the-fake-nickel). It skips installation ZIP creation and package checks. Ordinary Mac app and test builds do not run it. Workers can use it when their change needs Kobo checks. Require the quick Qt 5 syntax check, the quick native tests and targeted feature tests for local integration. Use the SDK compile, link and adapter tests for nightly, release or final validation of integrated changes on `develop` or `main`. Follow [Release evaluation](release-evaluation.md) for performance comparisons.

From the repository root, use `bash cmake/kobo/build.sh qt5 --check` or `qt6 --check` for one SDK. Set `KOBALT_CHECK_SOURCE_ROOT` only when using a newer check runner against another explicitly selected checkout. Checks reuse the selected checkout's incremental Kobo build directories and the shared dependency cache. A first check in a new worktree still compiles the application objects; later checks rebuild only stale inputs. The checks use the real SDKs and catch compile and link errors, including code hidden behind platform conditionals and in the test programs. The mod library and the tests share one compiled set of application objects. The tests check what the firmware adapters ask Nickel to do; they do not replace package or device validation. An unavailable runner fails the check without switching compilers.

### Kobo syntax check

The syntax check uses empty placeholders for generated `.moc` and `moc_*.cpp` includes. The SDK builds generate and compile the real meta-object code.

Run `cmake -P cmake/kobo/syntax.cmake` from the repository root to find Kobo compile errors on the Mac in seconds. It checks every source that the Kobo Qt5 and Qt6 builds compile, including the C files and the Kobo test programs. The native SDK compiler wrappers use the package sysroots and headers. Without the SDK, host Clang can use the cached image headers. Set `KOBALT_BUILD_BACKEND=native` to require the native SDK. Each lane uses the flags, definitions and warnings of its Kobo build. The check and `cmake/targets/kobo.cmake` read the same source lists, definitions and compile options from `cmake/kobo/sources.cmake`. Add a Kobo source, definition or option there, so the check and the build cannot differ. Only the legacy path repeats the image compiler flags. It uses the placeholder `syntax-check` for the version and the cache policies.

| Lane | Headers |
| --- | --- |
| `qt5` | Qt 5.2, the GCC 4.9 C++ library and the sysroot of the Qt5 image. |
| `qt6` | Qt 6.5, the GCC 11 C++ library and the glibc headers of the Qt6 image. |

The check finds missing C++17 library headers such as `<optional>` in GCC 4.9, Qt APIs that are newer than the SDK, Qt 6.5 deprecations such as the `QCryptographicHash::addData(const char *, qsizetype)` overload, `override` on a function that overrides nothing in the SDK, missing includes and `-Werror` warnings.

The default checks both lanes. To check one lane, put `-DSDK=qt5` or `-DSDK=qt6` before `-P`. Add `-DEVAL=ON` to also check the evaluation package of each selected lane: every source again with `KOBALT_SCENARIO_PLAYER` defined, and the scenario player. This doubles the work of a first run, so it is off by default.

Set `CMAKE_BUILD_PARALLEL_LEVEL` to a positive integer to limit simultaneous syntax checks. The check is incremental. A later run checks only the sources whose files, headers or flags changed. To check only some sources, give their paths as arguments. Each selected lane that compiles a source checks it. A header argument checks all sources of the selected lanes again, because the recorded dependencies decide which sources include it. The Ninja file, response files and recorded dependencies stay in `build/kobo-syntax/` in each worktree.

For a focused check, compare the checkout with a local commit or branch.

```sh
cmake -DSDK=qt5 -DCHANGED_FROM=develop -P cmake/kobo/syntax.cmake
```

- Git compares the current files directly with the named commit, including staged and unstaged edits. The check also includes untracked files that Git does not ignore. Use `HEAD` for local edits only.
- Each selected lane checks the changed sources it compiles. The command lists skipped paths. Headers, header templates (`.h.in`), included fragments, `CMakeLists.txt`, CMake scripts under `src/` and files under `cmake/`, `assets/` or `dependencies/` select the full lanes so Ninja can follow dependencies.
- The checker compares desktop headers and their template and asset inputs with hashes recorded at configuration. If the record is missing or a header is stale, rerun `cmake --preset mac` or `cmake --preset linux` from the repository root, then retry.
- If no targets match, the command reports that it checked nothing. Use the full command for integration. Omit `CHANGED_FROM` when passing explicit paths. Unsupported explicit sources are errors.

Only the legacy path copies its SDK headers out of the prepared image into `sdk-headers/` in the [dependency cache](#dependency-cache), so all worktrees share one copy for each image. This needs a running container engine and the image from `cmake/sdk-image.sh`. Later runs do not use the container engine until that image pin or the copy recipe in the script changes. The check never pulls or builds an image.

On the development Mac, a first run of one lane, including the header copy, took 7 to 12 seconds. A first check of both lanes with copied headers took 15 seconds while other builds ran. A run with no changes takes less than a second.

The check reads Kobalt's generated headers and the dependency headers from the desktop build. Configure the `mac` preset first, as described in [Mac](#mac). If the bundled font table is missing, the check builds it first.

The quick check runs the compiler in syntax-only mode. Use `mac-kobo-checks` on `develop` or `main` for full compile, link and adapter validation.

### Headless tests and screenshots

Run from the repository root after configuration:

```sh
cmake --build --preset mac-tests
ctest --preset mac
cmake --build --preset mac-screenshots
```

[Native validation](validation.md) owns the test lanes, labels, fixtures, guards and coverage. [Screenshots and gallery](validation/gallery.md) owns the gallery. This section keeps only what affects builds and scheduling.

- Schedule a full native suite separately from other full suites and heavy builds on the same Mac, including work in other checkouts. Keep the preset's parallelism within that run. Test deadlines measure wall time, so competing runs can exhaust a test's budget without an assertion failure.
- To build, run and record a full suite pass in one step, run `cmake -DPRESET=mac -P cmake/validation-record.cmake` from the repository root. The launcher's full-suite action, the release evaluation, the full gallery and Kobo packages record their own passes. A Claude Code hook refuses to repeat these runs on an unchanged tree. See [Validation guard](validation.md#validation-guard).
- The Mac test presets run six tests at a time. Desktop checks that follow the gallery's screen sizes run one row per size, both themes and 125% interface text, not every combination. Set `KOBALT_TEST_ALL_VARIANTS=1` to run every combination. Release approval requires this pass, and the release evaluation profile selects it. Desktop viewport and theme checks have a five-minute process timeout in both modes, because the mode is selected at test runtime. Gallery captures always use every combination.
- The `mac` build preset builds the interactive app. `mac-tests` builds every test executable, and `mac-fast-tests` builds only the fast lane. CTest does not build tests. Configure with `-DBUILD_TESTING=OFF` for an app-only build without Qt Test or zip.
- The app and tests reuse the same compiled desktop implementation and one dependency build. The model checks link a static archive of portable core objects, so they include only the objects they use.
- Neither test lane downloads books or rebuilds the SDK. The first full gallery run downloads the pinned screenshot books into `build/screenshot-books/`.
- To rebuild only the gallery HTML from the existing manifest and PNGs, run `cmake --build --preset mac --target screenshot-gallery`. It does not recapture images or download books.

Performance measurements use their own RelWithDebInfo directory, `build/desktop-mac-perf`. Configure it once with `cmake --preset mac-perf -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"`, then run `cmake --build --preset mac-perf`. `cmake --build --preset mac-eval` builds the comparison tool for [Release evaluation](release-evaluation.md), which records and compares tests, screenshots and timings.

### Out-of-tree add-ons

`KOBALT_ADDON_DIRS` lists folders outside this repository, separated by semicolons, that the desktop project adds after its test targets. Each folder needs a `CMakeLists.txt`. An add-on can link the public test targets, such as `kobalt-regression-runtime`, and inherits their dependencies and include paths, so it does not repeat the link lines when they change. `KOBALT_ROOT` names this checkout. Configure an add-on build into its own output folder, for example `cmake --preset mac -B /path/to/output -DKOBALT_ADDON_DIRS=/path/to/addon`, so the regular `build/desktop-mac` stays as it is. The setting is empty by default and needs `BUILD_TESTING`.

## Linux

Use a prepared native Qt 6.11 or newer Qt 6 SDK with Core, Gui, Widgets, Network and Sql. The kobuild Linux image provides one; [GitHub builds](#github-builds-and-tagged-releases) describes how to run the suite in it. Headless checks also need Test, matching GuiPrivate headers, and the minimal platform plugin. Desktop builds use sensorless orientation by default. Set `-DKOBALT_DESKTOP_SENSORS=ON` with a matching Qt Sensors module to run the real sensor adapter and sensor-specific integration assertions. Manual rotation and sensorless lifecycle checks run in the default build. Kobo and Android keep real sensor support. Install CMake 3.22 or later, Ninja, a C/C++ compiler, make, patch, Perl, pkg-config, Git, zip, and libpng/zlib development packages. Never build Qt modules as part of the application build. Distribution Qt packages are supported when they meet these requirements; keep all Qt components from the same SDK.

Run from the repository root:

```sh
cmake --preset linux
cmake --build --preset linux
cmake --build --preset linux-light-tests
ctest --preset linux-light
cmake --build --preset linux-light-screenshots
```

Pass `-DCMAKE_PREFIX_PATH=/path/to/qt` when using a separate SDK. The executable is `build/desktop-linux/Kobalt`; verified runtime assets are under `build/desktop-linux/assets/runtime/`. Building does not open a window. Linked-worktree builds have an isolated profile named after the worktree folder. Override it with `KOBALT_LINUX_VARIANT`, or use an empty value for the regular profile. Qt selects the platform application-data directory.

Linux performance runs require `taskset` from util-linux for CPU affinity. Linux provides the same light, fast, integration and full test lanes, performance and evaluation tools, and screenshot galleries as Mac. Substitute `linux` for `mac` in desktop preset commands. Full validation uses `cmake --build --preset linux-tests` then `ctest --preset linux`; full captures use `linux-screenshots`. Captures go to `build/screenshots/linux/` and `build/screenshots/linux-light/`. Tests use Fusion and the minimal platform plugin without X11, Wayland or a visible window. Each platform owns its output and temporary files. Compare screenshots with the same host and Qt SDK. GUI operation under X11/Wayland requires separate validation.

## Assets

### Control icons

Edit a file under [assets/icons](../assets/icons/) and rebuild your usual target. See the [artwork guide](../assets/icons/README.md) for the SVG format, examples and attribution. CMake compiles paths into `kobalt_icons.inc` in the platform build directory. Only [icons.cpp](../src/ui/controls/icons.cpp) includes it. No SVG parser runs on the device for these controls.

For a new feature icon, follow [word_icons.h](../src/ui/controls/word_icons.h). Declare an `extern const ControlIcon` in a header included only by the feature's callers and the renderer. In `icons.cpp`, add its ID before `FeatureIcon::End`, define the constant and map the ID to the generated artwork in `geometry()`. Include it in the [icon checks](../tests/unit/ui/controls/icons.cpp).

Keep the shared `ControlIcon` enum stable. Changing it recompiles controls across the app. A feature header limits recompilation to its consumers, and artwork edits only rebuild the renderer and relink affected binaries.

### Fonts

CI compares the Linux build’s generated table byte for byte with `assets/fonts/bundled_font_data.inc` on every build. To refresh the reference after an intentional change, run the following in a configured Linux checkout with the pinned Linux SDK. Review the diff and include it with the font or inspection change.

```sh
cmake --build build/desktop-linux --target kobalt-font-metadata
cp build/desktop-linux/bundled_font_data.inc assets/fonts/bundled_font_data.inc
```

The build generates `bundled_font_data.inc` in the build directory. The [font generator](../tools/fonts/generate.cpp) checks the staged single-face fonts against the manifest and inspects them with FreeType and Blaze. The engine and Library theme look up faces by verified SHA-256 digest. Unknown files use FreeType discovery. The CJK collection has its own face index list.

Desktop builds and the `kindle-native` preset run the generator before compiling the engine adapter. The [native SDK](#native-sdk) shares a single host generator across device builds. CI device builds use the checked-in table. Local Android release builds can reuse the host generator. Explicit container builds use the Linux SDK for the table in `build/font-metadata/`.

After changing the generator or its link dependencies, run `cmake --build build/desktop-mac --target check-font-tool` or use `build/desktop-linux` on Linux. This builds the standalone generator in a separate directory with `KOBALT_FONT_TOOL_ONLY=ON` and compares its table with the desktop build. Blaze links its image loader in both builds, so the standalone generator needs the EPUB raster decoder even though it only inspects fonts.

After changing fonts or inspection code, run the following checks on Mac. The test compares the table with the verified bundle and compares compiled registration with dynamic discovery.

```sh
cmake --build build/desktop-mac --target kobalt-font-sources-tests
ctest --test-dir build/desktop-mac -R '^platform\.font-sources$' --output-on-failure
```

On PocketBook, Kobalt checks the startup screen’s interface fonts against the manifest. It verifies the complete bundle once per task. On multicore devices, Kobalt can read the fonts while Qt starts and verify the bundle while InkView draws the startup screen. One worker can check a large file such as the CJK font collection while another checks the other files. Kobalt waits for both results before saving the verification record. USB storage export closes the task. The next launch verifies the bundle again. Deferred font reads still check the bytes against the manifest. Qt uses the interface faces for controls and image placeholders. The reading engine receives the full font catalogue.

On Kindle, Kobalt verifies the bundle once per reader process. The launcher waits for the reader to exit before allowing USB storage export. Deferred font reads still check the bytes against the manifest. Image placeholders reuse the registered interface family. If registration from memory fails, Kobalt retries from temporary font files and falls back to `DefaultSansSerif` if that also fails.

Kobo verifies the complete runtime asset bundle on the engine worker from the first queued startup callback. It retains that result for book openings. Pending or failed verification keeps the native reader available and disables Kobalt reading and private sleep screens. USB release invalidates the result only after the current storage handoff succeeds. Nickel's completed remount and library processing trigger a fresh verification. Ordinary library scans, cancellations before storage release and book openings do not repeat it. A cancellation after storage release rechecks when the profile becomes available again. Individual font reads retain their checksum checks.

Android verifies its private copy of the bundle at each launch. The interface and reading engine reuse that result during startup. Deferred font reads still check the bytes against the manifest. Desktop verifies the bundle on demand.

`assets/manifest.json` records the runtime file selection, version, sizes and SHA-256 checksums. Kobalt takes Amaron and Libron from their release ZIPs and the other collection fonts from the eBook Fonts archive. The archives are pinned in `dependencies/release-sources.json`. CMake verifies the archives in the shared dependency cache and extracts the faces listed in `assets/fonts/ebook-core.json` and `assets/fonts/ebook-supplemental.json` into the platform build directory. A cold checkout downloads each archive once. A release source bundle supplies all three archives for offline builds. Keep the manifest consistent when changing runtime assets. All platforms include bundled hyphenation pattern names and contents in the cache policy. Pattern changes rebuild disposable book caches without changing saved reading data.

Desktop, Kobo, Android, Kindle and PocketBook use `cmake/shared-inputs.cmake` for the generated `reader_styles.h` and `reader_hyphenation.h`, the cache policy, annotation store defaults, notice resources and shared definitions (`kobalt_shared_definitions`). Module CMake files under `src/` own shared source lists. Product files under `cmake/targets/` select host adapters and packaging. Kindle and PocketBook share `cmake/reader_device.cmake`.

Each platform uses `assets/CMakeLists.txt` to verify and stage the selected files under its own output directory. CMake tracks these inputs and removes retired files from the staging directory. The Mac app copies the runtime bundle into its Resources directory. Kobo packages it under `.adds/kobalt/releases/current/package/assets/`. Android embeds it as Qt resources. After verifying its current extracted bundle, Android removes old digest-named bundle directories. Failed installation keeps old bundles. Cleanup preserves unrelated entries and does not follow sibling symlinks. Artwork, notices and the three Styling sample HTML files are compiled from root `assets/`. Source metadata and unused font files are not copied into the runtime bundle.

The reader uses a verified `.khg` file when its source and payload checksums match. Kobalt ships packed copies where the format can represent the patterns and preserve their required notices. The asset manifest lists each pair. Each language falls back to its own XML if its packed file is missing, damaged or out of date. To regenerate a packed file after editing its XML, run the desktop test executable with both paths, for example `QT_QPA_PLATFORM=offscreen build/desktop-mac/kobalt-compiled-hyphenation-tests --compile assets/hyph/Dutch.pattern assets/hyph/Dutch.khg`. Update the file sizes and SHA-256 values in `assets/manifest.json`. The `engine.compiled-hyphenation` check reproduces the shipped files and compares break flags with the XML loader.

To regenerate the US English whole-word exceptions, run `cmake -P assets/convert-english-exceptions.cmake` from the repository root. It uses the checked-in upstream corpus under `tests/fixtures/hyphenation/` and preserves the general patterns and exceptions outside that corpus. Update the dictionary's size and SHA-256 in `assets/manifest.json` after a change. The `engine.publisher-markup` check compares the compiled engine's permitted breaks with all 1,753 corpus entries, including words with no permitted break. It also keeps the existing `seagull` result unchanged.

CMake generates the English string table from `assets/en.strings` and rejects missing keys in literal `strings::get` and `strings::key` calls under `src/`. A normal build checks edited source files and regenerates the table when the strings change. Only `src/support/strings.cpp` includes the table, so a copy edit recompiles that file and relinks its consumers. Adding or removing a source file still triggers configuration. The dictionary catalogue for downloads comes from `assets/dictionaries.json`, and the page style and search script of annotation exports come from `assets/export/`. CMake embeds them when it configures a build. Ordinary builds reconfigure after an edit to these files.

For how interface text is capitalized, see [Interface text](reader/interface.md#interface-text).

## OTA URLs

All local Kobalt builds require an ignored `.env` at the public checkout root, including development and test builds. If it is missing, copy [`.env.example`](../.env.example) to `.env` in the main checkout. A linked worktree uses the main checkout's file if it has no file of its own.

The official repository requires `KOBALT_UPDATE_API_URL` for Kobo packages and `KOBALT_ANDROID_UPDATE_API_URL` for Android releases. Enter the relevant HTTPS base URL directly in `.env`, including its OTA prefix. Use one unquoted `NAME=value` line per setting.

PocketBook and Kindle updates are optional. Set the environment variable `KOBALT_READER_UPDATE_URL` to the HTTPS URL of the website's `release.json` file before packaging both runtimes. You can also use the build settings file or a repository variable in CI. A blank or `NULL` value disables network checks. Official builds warn when the URL is missing, blank or `NULL`. The reader still checks existing slots and profile markers. Evaluation packages never enable it. Install the first enabled package manually.

PocketBook requires `pocketbookRestart: 1` in the asset manifest of each new package. This value means the new reader can take over the profile lock on restart. A PocketBook trial reader accepts only trial packages. Regular readers reject trial packages.

For paired packages and a local HTTPS server, see the [reader trial instructions](../tools/ota/reader-trial.txt). For an isolated trial, use `KOBALT_BUILD_BACKEND=native` with `bash cmake/kindle/build.sh` or `bash cmake/pocketbook/build.sh`. Set `KOBALT_READER_TRIAL_CA` to the absolute path of one public PEM certificate and `KOBALT_READER_UPDATE_URL` to `https://<private IPv4 address>:<port>/release.json`. Both runtimes must use the same settings. Only update requests to this host and port use this CA. The ZIP stays in `build/kobuild/kindle/` or `build/kobuild/pocketbook/`. The asset manifest identifies it with `readerTrial: true`. Kindle also records this in `Kobalt-build.json`. The build skips the ordinary package export. Do not distribute trial ZIPs. Unset the trial CA and restore your normal URL before the next build.

The feed uses `pocketbook`, `pocketbookBeta` and optionally `pocketbookNightly`. Kindle uses `kindle`, `kindleBeta` and optionally `kindleNightly`. Each compatible entry adds `ota.format` (`pocketbook-v1` or `kindle-v1`) and `ota.buildNumber` from the asset manifest. Serve the ZIP under `packages/` next to the feed. Its filename must include the SHA-256 digest. The reader accepts only higher build numbers. A new tag on the same commit cannot replace an installed build. Update the original launcher and selector through USB when they change. The reader trusts the HTTPS origin. The digest checks the download and does not provide an independent signature.

On a fork without an OTA service, leave both fields blank. The sample's `NULL` values also disable OTA. Local builds identify the official repository by the `origin` remote, including the project's own mirror. Exported values take precedence over the file. Kobo adapter checks (`--check`) can run with an empty file. Android debug builds use the URL only when it is exported.

GitHub Actions uses repository variables of the same names. The workflow identifies the official repository through the Actions repository name.

### Stage a Nightly

Use the same title for every platform. The staging tool formats `v1.0-nightly.1000` as `Kobalt v1.0 (nightly 1000)`. For an issue-specific build, add `--fix "fix for pagination"` to the upload command to get `Kobalt v1.0 (nightly 1000, fix for pagination)`. The package version stays unchanged.

Run `node tools/ota/stage.mjs --help` from a clean checkout with full history. Use Node.js 22 or later, Git, CMake, Bash and `unzip`. Select one target per run from `qt5`, `qt6`, `android`, `pocketbook` and `kindle`. Set `origin` to the trusted HTTPS origin of your update service, without a trailing slash. Kobo and Android use `$origin/ota`. Both PocketBook and Kindle runtimes must use `$origin/release.json`.

1. Put the trusted CI package and its original `build-<target>.json` in `build/release/`. Keep the original filenames. Staging accepts the older `Kobalt-android-arm64.apk` only when `Kobalt-android-universal.apk` is absent. Alternatively, add `--build` to the local check to run `tools/ci/build.sh`. This uses the CI prerequisites and can download SDK images. Android release builds require the [signing settings](#github-builds-and-tagged-releases). Never use signing credentials for a trial.
2. Run `node tools/ota/stage.mjs qt6 --origin "$origin"`. The local check compares the commit, first-parent number, Nightly version, target and SHA-256 with the package metadata. It checks the embedded revision and update URL. Metadata can be replaced along with the package. Obtain both from a trusted build. Keep all normal release checks.
3. Review the printed revision and digest. Only with explicit authorization, pipe the service token from a trusted secret provider into `node tools/ota/stage.mjs qt6 --origin "$origin" --upload --revision "$commit" --sha256 "$digest" --model "$model" --request "$request_file"`. Use the full commit ID, the actual model name and a file with the owner's exact request. Keep the token out of command arguments and logs. Verify the destination before sending anything.
4. Return the pending ID and build details to the owner. Stop for web approval and separate channel selection. If the receipt is missing or invalid, check the web interface before retrying.

Building the universal Android APK requires a revision with ARMv7 support and `QT_ANDROID_ARMV7_PATH` set to the matching Qt kit. Android verification needs the CI runtime inventory tools (`jq` and `shasum`), `ANDROID_HOME`, `KOBUILD_ANDROID_BUILD_TOOLS` and the trusted production `KOBALT_ANDROID_CERT_SHA256`. The tool checks both ARM libraries, the APK signer with `apksigner` and the production package and version with `aapt`. Missing evidence stops the upload.

The service must accept a multipart `POST /api/agent/builds` with bearer authentication and fields `file`, `title`, `model`, `request` and `otaChannel=nightly`. The tool requires HTTP 201, a 48-character hexadecimal `id`, matching `build` (`qt5-ota`, `qt6-ota` or the target), `version`, `buildNumber`, `sha256`, `otaChannel`, and both `approved` and `otaActive` set to false. It never follows redirects or sends approval requests.

### Emergency distribution

When GitHub is unavailable, use an independently verified production release and its original metadata. Stable requires a final tag such as `v1.0`. Beta requires a beta tag such as `v1.0-beta.3`. Check the target, embedded version, release configuration, revision, increasing build number, update URL and SHA-256 against the retained release record. For Android, verify the production package and signing certificate. Stop if evidence is missing or inconsistent. Never rename a Nightly, trial, debug or evaluation build for this purpose.

With explicit authorization, send the same multipart upload without `otaChannel` using your service's authenticated upload client. The Nightly tool cannot do this. Report the pending ID, intended channel and verification results. The owner must approve the build and separately confirm the exact emergency selection in the web interface. Restore GitHub there after recovery. See [Kobo update compatibility](reader/kobo-ota.md#download-and-install).

## Kobo

The Kobo target includes the [Kobalt Library](reader/library.md#kobo-and-tolino) model and interface. Shared controls and the Library use the C++ library APIs available in the prepared firmware SDK, including the older Qt5 target headers. Qt 5.2's moc cannot read `namespace a::b`, so a header with `Q_OBJECT` that the Kobo build compiles opens each namespace separately.

Page animations require a working display hook and a recognized hwtcon, mxcfb or Allwinner disp backend. The setting shows a compatibility warning for mxcfb and disp. The `-DKOBALT_PAGE_ANIMATIONS=OFF` build option keeps the setting unavailable on all backends. See [reader refresh behavior](reader/display.md) and the focused animation checks in [Display refresh checks](validation/display.md).

The Kobo target selects the suspend-inclusive boot clock for reading duration only. Android and desktop keep the Qt elapsed clock. This selection adds no timer or scheduled wakeup.

The `qt5` and `qt6` presets consume prepared kobuild SDKs, including Sensors. Compiler, sysroot and Qt repairs belong in kobuild. For [native builds](#native-sdk), skip the pulls. For container builds, pull the selected SDK images first.

```sh
docker pull ghcr.io/nicoverbruggen/kobuild:nickel-qt5-v0.7.0
docker pull ghcr.io/nicoverbruggen/kobuild:nickel-qt6-v0.7.0
KOBALT_BUILD_BACKEND=container bash cmake/kobo/build.sh qt5
KOBALT_BUILD_BACKEND=container bash cmake/kobo/build.sh qt6
```

The container launcher pins these images by digest. It mounts this worktree and the [dependency cache](#dependency-cache), configures CMake, which builds missing reader dependencies, and builds the application and installation ZIP. It does not pull or repair SDKs. Configure and build/package durations are printed separately. Parallelism defaults to two; set `JOBS` to change it.

Direct Kobo builds enable verbose diagnostics and produce `Kobalt-nickel-qtN-diagnostic.zip` under `build/kobuild/qt5/` or `build/kobuild/qt6/` (containers use `build/kobo-qt5/` or `build/kobo-qt6/`), alongside `libkobalt.so` with debug symbols. Tagged CI release builds, including beta releases, set `KOBALT_VERBOSE_DIAGNOSTICS=OFF` and produce `Kobalt-nickel-qtN.zip`. Branch builds and nightly/interim tags enable verbose diagnostics. CI exports both modes as `Kobalt-qtN.zip` for the OTA API and existing readers. The ZIP contains a stripped installation library and runtime assets. To reproduce release logging locally, run `KOBALT_VERBOSE_DIAGNOSTICS=OFF bash cmake/kobo/build.sh qt5` or use `qt6`. The launcher passes the logging choice on every configure, including when reusing an existing build directory. Qt5 uses `.kobo/KoboRoot.tgz`; Qt6 uses `.kobo/Kobo.tgz`. Packaging removes its staging directory and does no work when its inputs are unchanged. Both tar formats store only the library on the system partition, with numeric owner `0:0` and mode `0755`, regardless of the build user. The build launcher runs the `check-package` target after packaging to verify the member path, ownership and permissions. It checks that the reader payload exports the book menu hook and keeps the ZIP implementation private. The same check can be run in the prepared SDK with `cmake --build --preset qt5 --target check-package` or the Qt6 preset.

The build container has a CPU limit, so other work on the machine keeps its speed. The default is half of the host's CPUs, at least two and at most the CPUs of the container engine. Set `KOBALT_DOCKER_CPUS` to use a positive number of CPUs, for example `4` or `1.5`. A Kobo build also registers with the evaluation lock. While a performance evaluation runs in any worktree, a new Kobo build prints a message and waits for it. The `mac-kobo-checks` target uses the same script, so the same limit and lock apply. See [Machine load](release-evaluation.md#machine-load).

`bash cmake/kobo/build.sh qt5-eval` and `qt6-eval` build evaluation packages in `build/kobo-qt5-eval/` and `build/kobo-qt6-eval/`. They add the scenario player, the scenario file, the benchmark book and the diagnostics switch; see [Release evaluation](release-evaluation.md#device-scenarios).

### Kobo update verification

Configure the [OTA URL](#ota-urls) before packaging an official build. Kobalt appends the channel and platform, for example `/beta/qt6`.

Each Kobo ZIP includes an unsigned manifest at `.adds/kobalt/releases/current/manifest.json`. The package build records the version, firmware target, size and SHA-256 of each payload file. OTA downloads the matching GitHub release ZIP over HTTPS and verifies the manifest before installing it. Every update requires a reboot.

CI runs the standalone Kobo updater tests and both OTA test files during validation. Run `node --test tools/ota/stage.test.mjs tools/ota/reader-trial.test.mjs` with Node.js 22 or later and OpenSSL 3 for the OTA checks.

Configure `src/hosts/kobo/update` into `build/update` with the native Qt SDK on `CMAKE_PREFIX_PATH`, build it, and run `ctest --test-dir build/update --output-on-failure`. For Kobo UI tests, build with `KOBALT_UPDATE_TEST_SERVER=ON` and `KOBALT_UPDATE_API_URL=https://sync.fixture.test:8443/ota`. Serve a channel response such as `{"source":"github"}` at `/ota/<channel>/qt5` and `/ota/<channel>/qt6`. Serve the release list at `https://sync.fixture.test:8443/ota/releases` and the matching files under `/ota/download/<tag>/`. The test device must resolve the fixture hostname and trust its HTTPS certificate.

### Local Kobo OTA trial

Use the optional [Node.js server](../tools/ota/serve.mjs) with CMake on a trusted LAN. It serves one ZIP over HTTP. Anyone with the URL can download the ZIP. Anyone who can change network traffic can replace the offer and its ZIP. Keep trial packages out of public releases.

1. Choose a stable private IPv4 address on the build host and an unused port. Replace the sample address below. Use loopback only for tests on the host. Keep the same URL for both builds.
2. Build the first package from a full checkout and [install it manually](reader/installation.md). Use `qt6` instead of `qt5` for newer firmware.
3. Build a later commit with a higher first-parent count. Start the server with that ZIP. On the reader, open a sideloaded EPUB, turn a few pages and add a bookmark. Open **Settings → About → Manage updates → Check for updates now**.

```sh
id=$(node -p "require('node:crypto').randomBytes(24).toString('hex')")
trial="http://192.168.1.40:8080/ota/trial/$id"
KOBALT_UPDATE_API_URL="$trial" bash cmake/kobo/build.sh qt5
# Install the first build. After advancing to the next commit, keep the same shell.
KOBALT_UPDATE_API_URL="$trial" bash cmake/kobo/build.sh qt5
node tools/ota/serve.mjs "$trial" build/kobuild/qt5/Kobalt-nickel-qt5-diagnostic.zip
```

The server checks the version, build number, reader checksum and embedded URL. It holds a copy of the ZIP in memory. Stop it with Ctrl-C and restart it to change the offer.

Choose **Update Now**. After the Kobo restarts, wait for **Checking Kobalt installation** to finish successfully. Kobalt [confirms the update](reader/kobo-ota.md#first-boot-and-recovery) after it draws the first page of a built-in sample book.

Leave the Kobo untouched. If both builds support [returning to the book](reader/kobo-ota.md#first-boot-and-recovery), check that the same passage and bookmark appear without tapping the cover. Verify the new build number in **Settings → About**. Close the book and restart the Kobo again. Kobalt should stay installed and should not request another opening.

A path segment named `trial` selects the fixed Trial channel. For HTTP, use `/ota/trial/<id>` with letters, digits, underscores or hyphens in the ID. The reader appends `/trial/qt5` or `/trial/qt6`. The server offers the matching package and returns `{"source":"none"}` for the other target. The updater rejects redirects to other servers. Regular packages require HTTPS.

### Page-turn diagnostic package

Run `bash cmake/kobo/build.sh qt5-diagnostic` for firmware 4, or `qt6-diagnostic` for firmware 5 and 6. These use the regular reader with verbose diagnostics compiled on. They do not include the evaluation player or test books. Native outputs stay in `build/kobuild/qt5/` or `build/kobuild/qt6/`. Package names end in `-diagnostic.zip`. CI release packages keep verbose logging off unless `.adds/kobalt/diagnostics-enabled` exists or `KOBALT_DIAGNOSTICS=1` is set at startup. See [page-turn diagnostics](validation/diagnostics.md#page-turn-diagnostics) for event meanings and limits.

## Android

The Android project builds a signed debug APK through Qt's standard CMake `apk` target. Its build first runs the plain Java selected-folder checks with the SDK JDK. See [Android resource folders](reader/android.md#resource-folders) for choosing font, dictionary and custom-icon folders. Both [native builds](#native-sdk) and container builds target Android `arm64-v8a` by default. For container builds, Docker selects the host variant of the prepared image. Skip the pull for native builds.

```sh
docker pull ghcr.io/nicoverbruggen/kobuild:android-v0.7.0
KOBALT_BUILD_BACKEND=container bash cmake/android/build.sh
```

All release builds require both `arm64-v8a` and `armeabi-v7a`. For a release or a universal debug APK, set `QT_ANDROID_ARMV7_PATH` to an absolute path to the matching Qt 6.11.3 ARMv7 kit. To use the same prebuilt Qt Base and Qt Sensors archives as CI, start with a new directory. Run the download command once.

```sh
export QT_ANDROID_ARMV7_PATH="$PWD/build/qt-armv7"
cmake -P tools/ci/android-armv7.cmake
bash cmake/android/build.sh
```

Qt builds the native code and OpenSSL separately for each ABI. The universal build uses `build/kobuild/universal/android/` or `build/android-universal-HOST/`. Unset `QT_ANDROID_ARMV7_PATH` to return to the ARM64 debug build.

Local and CI release builds check both native library lists before signing and again before exporting the signed APK. The signed APK is `Kobalt-android-universal.apk`. Both ABIs use the same `android` update feed, package ID, signing certificate and version code. Increase the build number for each update, including the first universal APK.

CI builds the unsigned APK in the pinned Android image and records the Build Tools revision and a digest of `apksigner`, its JAR, `zipalign` and its bundled C++ library. After the native tests pass, signing uses the Ubuntu runner's JDK 21 and matching Build Tools. If those tools are unavailable or differ, the job uses the pinned image. Both paths run the same signing, certificate, alignment, runtime, notice and wrong-certificate checks. A failed check stops the job.

The container launcher pins the released image by digest. Set `KOBALT_ANDROID_IMAGE` only to select another prepared image for SDK validation. Host architectures use separate `build/android-amd64/` and `build/android-arm64/` outputs, so Qt host-tool caches cannot cross between them. The SDK bundles Gradle, and Qt's wrapper reads its checksum-pinned archive locally. Gradle plugin and application dependency downloads stay under `build/gradle/`. The launcher rejects concurrent use of one Android output and removes its container when finished. Compiler parallelism defaults to two; set `JOBS` to change it.

Use `bash cmake/android/build.sh eval` for the [Android benchmarks and device checks](release-evaluation.md#android-benchmarks). This builds an optimized reader with a debug signature so `adb run-as` can collect results. The separate Kobalt Eval app has no OTA updates. Its APK is `build/eval-device/android/Kobalt-android-eval.apk`.

Configure the [Android OTA URL](#ota-urls) before building an official release. Both Library and reader About screens open **Manage updates** inside the app. Kobalt checks `<base>/<channel>/android` for the selected channel. As on Kobo, Stable appears from v1.0-RC.1. Without a saved choice, release candidates and final builds use Stable. Other builds use Beta. Daily checks are off by default. When enabled, they run when a book opens on Wi-Fi. When the user accepts an offer, Kobalt downloads the APK, verifies its size, SHA-256, package, version code and signer, then opens the Android installer. Android may ask the user to allow Kobalt to install apps from this source. Builds without a URL omit the update action and installation permission.

The APK is `build/android-HOST/android-build/build/outputs/apk/debug/android-build-debug.apk`. It appears as **Kobalt Dev** in the Android launcher; release APKs appear as **Kobalt**. It uses `com.nicoverbruggen.kobalt.debug`, and the public debug key under `src/hosts/android/app/`. Android 9 or later is required. The universal APK also runs on 32-bit ARM devices. Release signing uses the explicit mode described below. BOOX selects Qt's SurfaceView container before creating windows so partial refresh metadata can reach the submitted buffers. Before Qt flushes the frame, `Surface.addEpdc` requests REGAL for text, GU for other UI regions and GC for Strong page regions. For full cleans Kobalt requests `ViewUpdateHelper.applyGCOnce()` on a worker thread. If the helper is unavailable or throws, Kobalt falls back to full-surface GC through `Surface.addEpdc`. This path does not call `View.refreshScreen` or change the system waveform policy. Pending requests retry while the app is active, and the surface target is cleared when the activity loses focus or pauses. `KobaltBOOX` logs identify the selected transport and report initialization or submission failures. Successful submission does not prove a physical cleaning flash. Other Android devices use Qt's TextureView container so the reader can apply its warmth filter during Android composition. Library, book-opening and reader canvases share the BOOX frame transport. Returning to the Library retains a captured reader frame until its system-bar insets are ready. If the insets do not settle within 1.5 seconds, Kobalt shows the Library with the current insets. Both paths request GC cleanup. The Android window follows the activity's laid-out bounds at startup and after rotation. Only the Library canvas draws rules below Android's status bar and above its navigation controls; the fullscreen reader has neither rule.

## Kindle

For a local evaluation package, see [Kindle and PocketBook benchmarks](release-evaluation.md#kindle-and-pocketbook-benchmarks).

Kobalt for Kindle is a reader for recent jailbroken Kindles. Its display adapter supports MediaTek, Wario, Rex and Zelda controllers. It uses touch input and stock power and light services. Run it from the Kindle Library with its scriptlet or through an extension launcher such as KUALA. The launcher returns to the stock interface when Kobalt exits.

The [native build](#native-sdk) produces both runtimes in one command. The stock firmware check needs both pinned SDK images for their offscreen plugins. If a plugin is missing, the verifier reads it from the image without rebuilding the application. The verifier selects the ZIP with the same backend setting as the build.

The container build pins both kobuild v0.7.0 SDKs by digest. Each provides Qt 6.8.3 and an ARM toolchain for its firmware ABI. Both images run as Linux amd64 and need emulation on ARM64 hosts. Run these commands from the Kobalt root:

```sh
docker pull --platform linux/amd64 "$(sh cmake/sdk-image.sh kindle)"
docker pull --platform linux/amd64 "$(sh cmake/sdk-image.sh kindle-softfp)"
KOBALT_BUILD_BACKEND=container bash cmake/kindle/build.sh
bash cmake/kindle/sdk/prepare-runtime.sh
KOBALT_KINDLE_TARGET=kindle-softfp bash cmake/kindle/sdk/prepare-runtime.sh
KOBALT_BUILD_BACKEND=container bash cmake/kindle/verify-package.sh
```

The launcher uses the [shared dependency cache](#dependency-cache) and writes `Kobalt-kindle-universal.zip` under `build/kobuild/kindle/` or `build/kindle/` and its `.sha256` checksum. The ZIP includes `Kobalt-build.json` with the compiled first-parent commit count as `buildNumber`, the source revision, modified flag and a checksum for each executable. `cmake/kindle/archive.cmake` selects runtime files from the incremental installation, excludes user profiles, logs and asset-verification caches, and rejects symlinks. Entry order and modification times are fixed, but libarchive also records creation and access times, so regenerated ZIP checksums can differ. Neither archive bytes nor compiler output are guaranteed to match across runs. To regenerate only the ZIP after a successful container build, run `cmake -DBUILD="$PWD/build/kindle" -P cmake/kindle/archive.cmake` from the repository root.

Set `KOBALT_KINDLE_SDK_IMAGE` or `KOBALT_KINDLE_SOFTFP_SDK_IMAGE` to override the hard-float or soft-float SDK image. Runtime preparation extracts the stock libraries from checksum-pinned PW5 and PW3 firmware. Verification checks the ARM ABI and dependency closure, then runs the packaged reader against those libraries in a native-architecture QEMU userspace container. A generated archive is not a verified release. Run package verification and record the result before sharing it.

Follow the [installation instructions](kindle-install.md) for a supervised device test. The model code selects the display adapter and density. Before stopping stock services, the launcher checks the ARM dependency loader, framebuffer layout and multitouch capabilities. See the [list of experimentally supported Kindles](kindle-compatibility.md).

The build compiles both runtimes and writes one ZIP. Each runtime includes its reader, power bridge, libraries and Qt plugins. Both use the same assets, launcher and reading profile. The verifier extracts the same ZIP for both stock firmware tests.

For a headless host check, run the following from the repository root. See [Kindle validation](validation.md#kindle) for coverage.

```sh
cmake --preset kindle-native -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/macos"
cmake --build --preset kindle-native
ctest --preset kindle-native
```

After changing the Kindle splash or its wording, run `bash cmake/kindle/capture.sh` from the repository root with the updated native build. Check the return and restart screens in `build/screenshots/kindle/`. Copy the generated `kobalt-splash.png` from that directory to `src/hosts/kindle/launcher/` so the scriptlet can show the startup frame before Qt loads.

## PocketBook

For a local evaluation package, see [Kindle and PocketBook benchmarks](release-evaluation.md#kindle-and-pocketbook-benchmarks).

Run `bash cmake/pocketbook/build.sh` to build both 32-bit ARM readers and package them in `Kobalt-pocketbook-universal.zip` under `build/kobuild/pocketbook/` for native builds or `build/pocketbook/` for containers. Extract it at the root of PocketBook USB storage. Applications and Open with select the reader for the firmware ABI. Both readers use the same assets and existing profile.

The container build uses two Linux AMD64 SDK images. Pull the pinned soft-float image with `docker pull --platform linux/amd64 "$(sh cmake/sdk-image.sh pocketbook)"`. Pull the pinned v0.8.0 Rockchip image with `docker pull --platform linux/amd64 "$(sh cmake/sdk-image.sh pocketbook-armhf)"`. Set `KOBALT_POCKETBOOK_SDK_IMAGE` or `KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE` to override either image. For Podman, use `podman pull` and set `CONTAINER_ENGINE=podman`. Each build checks its ARM ABI, loader, libraries and glibc requirements. The ZIP records the build number in `applications/kobalt/assets/manifest.json`.

The native compiler searches Blaze's libjpeg-turbo include directory before the PocketBook SDK headers. The Rockchip SDK ships JPEG v8 headers, but Kobalt links the v6b ABI. The decoder checks this at compile time. If the check fails, verify the include paths and the linked archive together.

See [device support](device-support.md#pocketbook) and [PocketBook validation](validation/pocketbook.md) for compatibility and test coverage.

## Code formatting

First-party C and C++ code uses the Qt project style in `.clang-format`. Format changed files with clang-format 21 before you commit, for example `xcrun clang-format -i FILE` on the Mac. A newer major version can format untouched lines differently. The style keeps string literals and comment text as written. `.clang-format-ignore` excludes `dependencies/` and the vendored NickelHook files. `.git-blame-ignore-revs` lists whole-tree formatting commits. Run `git config blame.ignoreRevsFile .git-blame-ignore-revs` once, and `git blame` skips them.

### Optional C++ checks

Use clang-tidy 21 to check selected first-party C++ sources for correctness and performance issues. Configure the desktop build with a compilation database and build the tests to generate the required headers. For example, from the repository root on Mac:

```sh
cmake --preset mac -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON && cmake --build --preset mac-tests
cmake -DBUILD=build/desktop-mac -P tools/checks/tidy.cmake src/reading/appearance_settings.cpp
```

Pass one or more source paths. The script reports files outside the desktop compilation database, engine sources and vendored code as unchecked. It fails if no files qualify. Review warnings against the supported SDKs, including Qt 5.2. The check never edits files. Normal builds do not need clang-tidy.

## Dependencies and validation

All targets build the AVIF and JPEG XL decoders from pinned source archives. Install Perl on the build host so libaom can generate its headers. On older Kindle and PocketBook SDKs, the AVIF libraries use the compiler's `_Static_assert` when the C headers lack `static_assert`. The decoders need no image plugins on the device.

Kobalt links `libjxl_dec` to avoid building the JPEG XL encoder, which exceeds the ARM instruction range on Kobo. The Qt 5 build also keeps the SDK's unsized `delete` because its C++ runtime has no sized `delete`.

Kobalt builds Blaze, its hard fork of CREngine, from the source in this repository. Its text/image libraries use the versions and patches recorded in `dependencies/`. Android also builds OpenSSL and downloads the pinned BOOX compatibility JAR. These application dependencies are separate from Qt SDK production. A change to a third-party recipe, patch or source pin selects a new dependency set; application and engine source changes reuse that set.

### Local engine source

Desktop, Kobo and Android builds compile the Blaze source at `src/engine/blaze`. No separate checkout, symlink or source override is needed. Configuration prints `Blaze: repository source` and the path. This is also the source used by release evaluation and source archives.

`dependencies/local-engine.cmake` builds the engine under each platform's output directory in `blaze/`. The nested build uses `KOBALT_DEPENDENCY_JOBS` (two by default). Engine edits rebuild only the affected engine objects. Its libraries still come from the shared dependency cache. The old pinned CREngine download and build are no longer part of that cache, and the former CREngine patch series is retained in Git history. Its changes are integrated into the repository source.

The first configure after this separation creates a new dependency set for each SDK because the recipes changed. Later engine edits do not change the dependency key. The import itself does not invalidate parsed-book caches; parser or layout changes still follow [Storage compatibility](storage.md).

## Dependency cache

All worktrees of a repository share compiled dependencies. The cache is `build/dependency-cache/` in the main checkout. Configuration finds it through Git's common directory, so every linked worktree uses the same folder. A tree without Git, such as an extracted source bundle, uses its own `build/dependency-cache/`. To use another folder, set `KOBALT_DEPENDENCY_CACHE` to an absolute path, as a CMake variable or in the environment. The environment value applies when a build directory is first configured.

CMake dependencies use Release builds. Autotools dependencies use `-O2`, followed by the caller's C flags so explicit overrides take precedence. Setting `CFLAGS` for position-independent code must not disable Autoconf's default optimization. Autotools builds keep their assertions enabled unless the caller disables them.

| Path | Contents |
| --- | --- |
| `downloads/<name>-<SHA-256>.tar` | Verified source archives, shared by all platforms. |
| `<key>/` | One third-party dependency set: patched sources, library build trees and installed libraries in `install/`. |
| `<key>/complete` | The publication marker. A set without it is unfinished and is never used. |
| `<key>.lock` | The lock held while the set builds. |
| `sdk-headers/<sdk>-<key>/` | The Kobo SDK headers of the [syntax check](#kobo-syntax-check). The key is a hash of the pinned image digest and the copy recipe. |

The key is a hash of the compiler, compiler flags, system, Qt SDK, toolchain contents, prepared SDK image, libpng choice, third-party source pins, recipes and active patches. It does not contain the checkout path or repository engine source. Worktrees with the same pins and patches share one set. A change to a pin, recipe or patch selects a new key, and other worktrees keep their set. The Mac `mac` and `mac-perf` builds share one set, and so do each Kobo SDK's regular, evaluation and diagnostic builds. Application and engine objects stay in each worktree.

GitHub Actions caches compiled dependencies separately for each platform and SDK configuration. The dependency-cache action combines the target, host, pinned SDK digest and presets with the recipe hash from `cmake -DPRINT_RECIPE_HASH=ON -P dependencies/cache.cmake`. Universal Android also includes the ARMv7 kit pins. Header-only mDNS and Blaze changes reuse compiled dependencies. CMake still checks the compiler, flags and toolchain before using a compiled set.

When a set is missing, configuration takes its lock, builds it in place and then publishes the `complete` marker by rename. Another configuration that needs the same set waits for the lock and then uses the result. A failed or interrupted build never writes the marker. The next attempt continues it when it comes from the same checkout, and starts again otherwise. A published set is never changed. A cache hit never skips a checksum check: the key contains the pinned checksums, a set is built only from verified archives, a cached download is verified again on every use and bundled archives are checked on every configuration. On the development Mac with two dependency jobs, a second worktree configured in 2 seconds for the Mac and in 1 second for each Kobo SDK. Building a missing set took one to one and a half minutes, depending on download speed.

For HTTP errors and common network failures, CMake retries the archive download after one second and then after two seconds. If the downloaded archive fails verification or a bundled archive is missing, CMake stops immediately.

Do not move or rename the cache. Installed CMake and pkg-config files contain its absolute path. To use another location, set `KOBALT_DEPENDENCY_CACHE` and let configuration build the sets there. Delete a `<key>/` folder that no branch uses to free space, but only while no build runs. An interrupted download leaves a `*.partial` file in `downloads/`; it is never used and can be deleted at the same time. Never edit files inside a published set.

The syntax check copies SDK headers into a `*.partial` folder in `sdk-headers/` and then renames it into place. A concurrent run sees a whole copy or none. When two runs copy the same headers at the same time, the first rename wins and the other run removes its copy. An interrupted copy leaves its `*.partial` folder; it is never used. Delete it, or an `sdk-headers/` entry that no branch uses, only while no syntax check runs.

The Kobo and Android launchers create the cache on the host, so it belongs to the host user. They mount it at the fixed container path `/dependency-cache`, so all container builds store the same paths. Container builds lock each other out. File locks do not reach across the bind mount between the Mac and a container, measured with OrbStack. The Mac and a container never build the same key, because the compiler and system are part of it. They share only `downloads/`, where each archive is downloaded under a temporary name, verified and then renamed into place without a lock.

Release evaluation exports build their dependencies in their own cache; see [Release evaluation](release-evaluation.md). Desktop test configuration checks optimization flags in the generated dependency Makefiles while the dependency cache is available. The fast check `build.dependencyCache` covers the cache location, locking, publication, failure handling and archive verification with its own fixtures. It does not need the builder’s dependency cache, so CI test shards can run from the runtime archive alone.

Stop and reap run-owned helper processes and remove temporary profiles, staging directories and containers after each run. Keep current outputs, useful measurements and incremental caches. Native desktop, model, renderer and session checks cover the paths listed above. [Native validation](validation.md#feature-coverage-and-limits) records the remaining corpus, gesture and platform gaps. These checks do not establish firmware compatibility or physical-device display behavior.

## GitHub builds and tagged releases

`.github/workflows/ci.yml` builds both Kobo ZIPs, the universal Kindle ZIP, the universal PocketBook ZIP and a signed Android release APK on branch pushes and tags. Helper checks validate version inputs, source pins and missing-key failures. Once the supersession check allows a run, the desktop build starts alongside the helper checks. Platform builds and desktop test shards wait for the checks to pass. `native-build` compiles the suite once in the pinned kobuild Linux image `linux-v0.7.0`. By default, three `native-tests` jobs run it with `tools/ci/native-tests.sh`. Branch runs use representative variants. Tags, including manual runs on a tag, require all variants. Android builds the unsigned release APK and runs unit tests without signing credentials. After all native shards pass, the signing job checks the APK digest before it loads the key. The draft requires the native checks, verified packages and source archive.

CI uses the pinned native Linux SDK for both Kobo targets and both Kindle and PocketBook ABIs on every branch and tag. The pinned Linux desktop image supplies Qt for font generation and the desktop suite. Android release jobs use the Android container SDK.

Kobo jobs install `qemu-user` for the ARM adapter tests. Tests and packaging use the same logging mode and Ninja directory, so packaging reuses the tested objects. Branches and nightly and interim tags use `build/kobuild/tests/<target>/` with verbose diagnostics. Other tags use `build/kobuild/release/tests/<target>/` with release logging. RC2 opens the diagnostic ZIP name for its binary checks. During those checks a temporary link points to the release ZIP. CI copies the checked archive to `build/release/Kobalt-<target>.zip` and records its SHA-256 and SDK identity in `build-<target>.json`.

CI builds the Linux test suite once alongside validation. Validation publishes the SHA-256 of the checked-in [font table](#fonts). Each device job starts after validation, verifies its staged copy against that digest and checks the runtime assets against the manifest. The Linux build independently regenerates the table. A mismatch blocks native test shards, Android signing and draft releases.

Kindle and PocketBook compile each ABI on a separate runner. Each runtime archive carries the installed tree with its permissions, the SDK identity and the compiled build header. The assembly jobs check the SDK digest, source revision and build number, then run the same universal packagers as local builds. Each Kobo job runs the [Kobo adapter tests](validation/kobo.md#pewter-the-fake-nickel) before it builds its package, and checks the system archive member, numeric root ownership and executable permissions. Desktop application builds and screenshot galleries run locally through the Mac or Linux presets; they are not CI jobs.

CI saves the compiled dependency cache separately for Linux, both Kobo targets, each Kindle and PocketBook ABI and Android. The cache action uses Node.js 24 on the GitHub-hosted runner. CI has no fallback key for compiled dependencies. Configuration selects the dependency set by content and builds it if missing. Android also saves Gradle packages, and the source archive job saves checksum-verified upstream downloads.

On Linux and Android, targets with precompiled headers use `ccache` in [depend mode](https://ccache.dev/manual/4.12.2.html#_the_depend_mode) when it is the C++ compiler launcher. Only those targets enable the [required PCH settings](https://ccache.dev/manual/4.12.2.html#_precompiled_headers) (`pch_defines,time_macros`). Their C++ sources must avoid time macros (`-Werror=date-time`). Keep headers independent of source-specific definitions.

Linux limits the desktop compiler cache (`ccache`) to 1.5 GB. The nested desktop Blaze build uses the same compiler launchers. The universal Android build shares a 600 MB cache across both ABIs. Other device jobs limit each cache to 300 MB. Platform jobs use the checksum-pinned `ccache` binary in `.github/actions/compiler-cache`. Native Kobo builds run `ccache` after the SDK launcher sets the compiler environment. CI keeps a separate object cache per target and SDK digest. After restoring the cache, CI resets the statistics so each job reports its own hits and misses. Each commit can save an updated cache. Reruns of the same commit reuse that cache without saving another copy. Signing keys and test profiles are not cached.

The package jobs use the runner's available CPUs by default. Set `JOBS` to select another limit. Local platform launchers still default to two jobs.

Newer branch runs cancel older runs on the same branch. A release-tag push cancels automatic `main` and `develop` runs for the exact same commit. A branch push skips its build when a release run for that commit is active or already successful. Failed release runs do not suppress a later branch build. Manual runs remain explicit requests; a tag does not cancel them. Tags never cancel another tag or a branch run for a different commit.

Native CI uses LLD and keeps the default Qt autogen dependencies. The manual workflow offers linker, autogen-dependency and shard-count controls for comparisons. Its optional linker benchmark alternates GNU ld and LLD using the same objects on the same runner. These extra links are reported separately from ordinary build time. The CI builder omits debug sections at link time and excludes object files and static archives from the one-day runtime artifact. Local test runs and sanitizer builds keep debug information.

The builder uses previous CTest timings to assign each test to the shard with the least work, starting with the longest test. New tests get an estimate of one second. The plan in the runtime artifact gives each runner its test indices and a CTest cost file. Parallel CTest starts the longest tests first. The estimates have zero recorded runs so they do not affect the new measurements. Only three-shard runs update the timing caches. Manual runs with one or two shards use the same history for comparison.

To run the CI suite locally in the same image, run `bash tools/ci/native-tests.sh` from the repository root. In a linked worktree the runner mounts that checkout and its read-only Git metadata so the build can identify the source revision. It pulls the pinned image. Set `KOBALT_LINUX_IMAGE` to use another prepared image without pulling, such as a local kobuild build, and `JOBS` to set the parallelism. The local default remains the ordinary compiler and linker; set `KOBALT_COMPILER_CACHE=1` and `KOBALT_NATIVE_LINKER=lld` to use the CI tools. `KOBALT_NATIVE_AUTOGEN_DEPENDS=OFF` selects the optional scheduling experiment.

`native-tests.sh build` compiles the suite. `native-tests.sh test` runs the existing suite. `KOBALT_TEST_SHARD` and `KOBALT_TEST_SHARDS` select an exhaustive CTest index partition. Outside GitHub, set `KOBALT_TEST_ALL_VARIANTS=1` to measure the tagged-release coverage locally. Outputs go to `build/desktop-linux/` and dependencies to the shared dependency cache.

Use the following steps to run the CI schedule locally.

1. Export `KOBALT_TEST_SHARDS=3` and run `bash tools/ci/native-tests.sh build`.
2. If available, copy previous shard timings from `build/desktop-linux/Testing/Temporary/CTestCostData.txt` to `build/costs-1.txt`, `build/costs-2.txt` and `build/costs-3.txt`, one file per shard.
3. Run `node tools/ci/native-shards.cjs` once. Set `KOBALT_USE_SHARD_PLAN=1` and run `bash tools/ci/native-tests.sh test` with `KOBALT_TEST_SHARD` set to each shard number in turn. Each run replaces the local CTest timing file.

Set `KOBALT_NATIVE_SANITIZE=1` for [desktop memory checks](validation.md#desktop-memory-checks). This mode uses `build/desktop-linux-sanitize/` and a focused serial test run. Use one shard and leave linker benchmarking off.

About shows the release version, build number, and source revision. Local and CI builds use `git rev-list --first-parent --count HEAD` in a complete clone. Each commit on the first-parent history adds one, including a merge commit. Adding a tag or rebuilding the same commit keeps the same number. To offer the final release to users of the release candidate, build the final packages from a later first-parent commit. Source exports carry the computed `buildNumber` in `source-info.json`. CI writes the same integer to each `build-<target>.json` alongside the package version, target and SHA-256 digest. Run `cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake` to print it. Parallel branches and local edits can share a number. Publish updates from `main` and preserve its first-parent history. Kobo compares numbers when both packages have one and uses version tags for older packages. Android stores the same integer in the APK manifest.

A release tag on the exact build commit supplies the displayed version and Android version name, such as `v1.0-beta.12`. An untagged commit uses `v<targetVersion>-nightly.<build number>`. The target version comes from `assets/manifest.json`. When several release tags point to the same commit, a tag-triggered CI build uses the triggering tag. Other builds report the ambiguity. The release package filenames are `Kobalt-qt5.zip`, `Kobalt-qt6.zip`, `Kobalt-android-universal.apk`, `Kobalt-kindle-universal.zip`, `Kobalt-pocketbook-universal.zip` and `Kobalt-sources.tar.gz`.

Add these repository secrets under GitHub Settings → Secrets and variables → Actions:

| Secret | Value |
| --- | --- |
| `ANDROID_KEYSTORE_BASE64` | Base64 encoding of the release keystore file. |
| `ANDROID_KEYSTORE_PASSWORD` | Keystore password. |
| `ANDROID_KEY_ALIAS` | Signing-key alias in that keystore. |
| `ANDROID_KEY_PASSWORD` | Password for that signing key. |

Use repository secrets for this workflow. Environment secrets are available only to jobs that select that environment; the Android job does not select one. Variables hold configuration that does not need secrecy. The certificate fingerprint is public information, so it belongs in a repository variable.

Existing PKCS#12 (`.p12`) keystores are supported. Use the same signing key for future updates. For a P12 with one shared password, set both password secrets to that password. The key alias identifies the entry inside the keystore; it is not the application ID. The release application ID is already `com.nicoverbruggen.kobalt`.

On macOS, install Java if needed and make its tools available in the current terminal:

```sh
brew install openjdk@21
export PATH="$(brew --prefix openjdk@21)/bin:$PATH"
```

From the folder containing the keystore, inspect its alias and certificate. Replace the example filename and alias with your own. `keytool` prompts for the password; do not put it on the command line.

```sh
keytool -list -v -storetype PKCS12 -keystore release.p12
keytool -list -v -storetype PKCS12 -keystore release.p12 -alias YOUR_ALIAS
```

Copy the encoded P12 to the clipboard, then paste it into the `ANDROID_KEYSTORE_BASE64` repository secret:

```sh
base64 < release.p12 | tr -d '\n' | pbcopy
```

In the certificate output, use `SHA256`, not `SHA1`. Create `ANDROID_CERT_SHA256` under Actions → Variables → New repository variable. Its value must be 64 hexadecimal characters without colons or the `SHA256:` label. This command copies the fingerprint without colons:

```sh
keytool -list -v -storetype PKCS12 -keystore release.p12 -alias YOUR_ALIAS |
  awk '/SHA256:/ {gsub(/:/, "", $2); printf "%s", $2}' |
  pbcopy
```

Never put passwords or the encoded keystore in tracked files, build arguments or workflow logs. GitHub can report secret names but cannot return their values. A successful signing run verifies the actual keystore, passwords, alias and certificate match; the presence of the settings alone does not.

The workflow uses the prepared SDK's `zipalign` and `apksigner`. It verifies the signature, compares the certificate with `ANDROID_CERT_SHA256` and checks 16 KiB alignment before retaining an APK. Missing secrets or a mismatched certificate fail the job. Release builds use `com.nicoverbruggen.kobalt`. Android uses the shared build number as its version code. Changing the key prevents normal updates to existing installations.

For a local release build, prepare the [ARMv7 kit](#android) and export `QT_ANDROID_ARMV7_PATH`. Set `KOBALT_ANDROID_RELEASE=1`, `KOBALT_ANDROID_KEYSTORE`, `KOBALT_ANDROID_KEY_ALIAS`, `KOBALT_ANDROID_KEYSTORE_PASSWORD`, `KOBALT_ANDROID_KEY_PASSWORD` and `KOBALT_ANDROID_CERT_SHA256`, then run `bash cmake/android/build.sh`. The keystore is mounted read-only. Passwords pass through the environment. The output is `build/android-universal-HOST/Kobalt-android-universal.apk`, with `Kobalt-android-universal.apk.signing.txt` beside it. Ordinary local builds keep the signed debug APK described above.

`tools/ci/source-archive.sh` archives tracked application sources at `HEAD`, pinned application dependency archives, font sources and the exact Qtbase and QtSensors sources used by the Android SDK. The bundle records exact prepared SDK image digests and links to the corresponding `kobuild` recipe commits and upstream source pins. Compiler and tool sources remain referenced through `kobuild`; `dependencies/android-runtime.json` records the LLVM runtime source and recipe revisions. `dependencies/release-sources.json` adds release-source inputs to the application dependency manifest. Each downloaded or cached input must match its SHA-256. Ignored files, local profiles, signing keys and build outputs are excluded. Commit release changes before using this archive for a release, because uncommitted edits are not included.

Extract the archive and run the documented build commands from its `application/` folder. `source-info.json` retains the source commit, version and build number without a Git checkout. The `upstream/` folder is inside the application tree so container builds can use it through their normal mount. Install the prepared SDK or pull its pinned image first; the bundle does not include a compiled SDK or Android Gradle packages. Run `bash tools/ci/check-source-archive.sh` with `jq` and `shasum` installed. It checks the bundled release sources against their pins, the launchers, the Android manifest template and the Android, Kindle and Kobo migration test inputs. It then configures Kobo Qt 6 with networking disabled. Tag builds run this check before retaining the source artifact. Branch builds skip source archive assembly and verification.

The Android build also runs the Gradle unit tests for its selected debug or release variant, including deferred KOSync reconciliation and request ownership. The generated Gradle project selects that tested build type explicitly. AGP 9 otherwise creates only debug unit test tasks. WorkManager is pinned to `androidx.work:work-runtime:2.11.2`.

Android uses dynamically linked Qt libraries. To use a modified compatible Qt SDK, prepare it through `kobuild`, then rebuild Kobalt with that SDK and sign the APK with your own key. A different key cannot update an official installation. Use the separate debug application ID for testing, or back up app data before removing the official installation.

Successful tag builds assemble a draft GitHub release with the five packages, source archive, build metadata, Android signing report and `SHA256SUMS`. GitHub shows a display label for each asset. For example, `Kobalt for Kobo OS 4` downloads as `Kobalt-qt5.zip`. Review the draft and its signing report before publishing. CI refuses to overwrite published releases. Branch builds retain workflow artifacts only.

### Local package exports

Local packaging commands print the path to the exported package under the primary checkout’s `out/` directory. Set `kobalt.packageOutputDir` in local Git config to choose another directory. Relative paths start at the primary checkout, including for linked worktrees. The Kobo GUI uses the same scripts. CI and source archives keep their native output paths.

The packaging scripts call `cmake/export-package.cmake` after package validation. The installation ZIPs are `Kobalt-nickel-qt5.zip`, `Kobalt-nickel-qt6.zip`, `Kobalt-kindle-universal.zip` and `Kobalt-pocketbook-universal.zip`. Kindle and PocketBook packages go in the checkout’s `release/` export subfolder alongside Kobo release packages. Android exports include the build number in the APK filename. Each checkout, target and variant retains its latest successful export. The adjacent JSON records the source commit, modified flag and SHA-256 digest. The Kindle ZIP also has a checksum file naming the exported package. Verify the Kindle runtimes before sharing an experimental build.
