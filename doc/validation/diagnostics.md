# Diagnostics checks

Label `diagnostics`. Build `mac-tests`, then run `ctest --preset mac -L diagnostics` from the repository root. `ctest --preset mac -N -L diagnostics` lists its tests.

These checks cover the diagnostic log, its batches and limits, descriptor-exhaustion reports, crash reports, the storage diagnostics in the desktop app and the Kobo standby input guard and diagnostics. `platform.standby-input` and `platform.standby-diagnostics` run the Kobo standby code with injected reads, writes and hooks, in processes with and without verbose diagnostics. [Page-turn diagnostics](#page-turn-diagnostics) describes the events that these checks protect.

- Hosts install providers for process measurements, descriptor summaries, boot time and startup metadata before logging starts.
  - Shared diagnostics retain app counters, batching and pressure reporting. An absent measurement stays absent.
  - The model checks cover supplied and unavailable measurements, worker-thread sampling and boot-clock fields.
  - Kobo reads the firmware and model UUID from `.kobo/version` and omits the serial number. Diagnostics record `hardware_family` alongside a valid `hardware_uuid`. The [model list](../../src/hosts/kobo/common/device_version.h) groups the Clara BW, Clara Colour and Libra Colour as `recent`. Older Kobo models with up to 256 MiB of RAM are `vintage`. Other listed models are `legacy`. Unlisted IDs are `unknown`.
  - Kobo owns descriptor naming for its folders.

## Asking a contributor for Kobo diagnostics

Use this reply when a contributor can try to reproduce a problem on their Kobo:

> Could you capture a Kobalt log the next time this happens?
>
> 1. In Kobalt, open **Settings > System > Developer** and turn on **Debug mode**.
> 2. Open the **Debug** tab, turn on **Detailed diagnostics**, then close Settings. If Detailed diagnostics is already checked, you can go straight to the next step.
> 3. Try to reproduce the problem. After it happens, connect the Kobo to your computer. You can leave the book open. If the Kobo asks whether to connect, tap **Connect**.
> 4. On the Kobo drive, open `.adds/kobalt/diagnostics/`. If you can't see `.adds`, enable hidden files in your file manager.
> 5. Copy `events.jsonl` to your computer and compress it into a ZIP file. Drag the ZIP into the reply box on this GitHub thread, briefly describe what happened, then post the reply.
>
> Afterwards, you can turn Detailed diagnostics and Debug mode back off if you enabled them for this report.

## Kobo startup

- `startup-failsafe-failed` means NickelHook could not move the library before registration. Kobalt reports a storage problem. A temporary wait for a portrait screen does not trigger a compatibility warning.
- `startup-hooks-failed` means NickelHook could not initialize Kobalt. The `hook` field names the required Kobalt function if registration failed. Check `firmware-rejected`, `hardware-rejected` and `native-api-unavailable` for failures after hook installation.
- For `startup-deferred` with `reason=lifecycle`, check the preceding `screensaver-power-hook` events. `sleep-only` identifies the older sleep hooks. `wrapped` means Kobalt calls Screensaver. `chained` means Screensaver calls Kobalt. These values describe the hooks, not an installed version.
- If `ready=false`, `reason` identifies a missing table, symbol or descriptor, a replacement from another library, an invalid descriptor, an unknown callback chain or multiple instances. Kobalt leaves the callbacks unchanged.
- `startup-alert` records whether Nickel showed the dialog (`native=true`) or Kobalt used a Qt message box. A pending alert waits for the main window and clears if the reader recovers before it appears.

### Timing startup and the first opening

With detailed diagnostics enabled, compare the first launch after an upgrade with the next launch using the same profile.

- `preview-migration` reports `ok` and `elapsed_ms` for the startup cleanup in `cache/previews`. The timer runs before the logger starts. In a packaged reader the separate cleanup under `userdata/cache/previews` runs inside `prepare-profile`.
- Pair `operation-start` and `operation-end` by `operation_id`. Check `asset-verification` on the worker, the longest individual `prepare-control-part` on the UI thread, and `cancel-preload` when releasing a session. The last measurement covers the cancellation call, including installation sample teardown. Worker activity may continue afterward.
- `request-reader-controls` can return early while assets are pending. It can include the first control part. Look for `prepare-toolbar`, `prepare-appearance`, `prepare-header-footer`, `prepare-settings` and `prepare-zen` inside the control timings. These measure construction. `prepare-polish` and `prepare-theme` measure the subsequent widget and palette work.
- On a previously validated boot, `asset-verification` includes `prepare-placeholder-files` and `prepare-system-fonts` on the worker. Compare their end times with `assets-checked` on the UI thread. A gap can include Nickel's first display refresh. The first `prepare-control-part` still creates the session. `reader-fonts-prepared` measures the engine's subsequent font work.
- On ordinary startup, `request-book-preload` follows the last control part. Check `book-preload-skipped` for recent input (`touch`), automatic opening disabled (`nickel`) or an active or unknown import state (`import`). A skip can occur before lookup or during dispatch.
- `preload-lookup` covers the worker lookup of the last book. `preload-dispatch` covers the UI callback that checks eligibility and starts the engine. Use `book-preload-start` to confirm that the book actually started loading. Compare it with the first touch (`input-acquired` on Qt 5 or `input-driver-read` on Qt 6), `book-preload-end` or `book-preload-cancelled`, then `reader-shown`.
- `ui-queue-delay` measures how long a queued callback waits from a request to prepare controls or start loading. Other work in Nickel can contribute. Compare the `start-loading` delay with `prepare-profile`, its nested `profile-database` waits, the first loading paint (`opening-first-frame`, if shown) and the first reading paint (`reader-shown`).
- Check `dictionary-scan` during opening. A completed scan reports `dictionary-scan-counts` with cached, attempted and added dictionaries. The scanner retries invalid files, so `skipped_invalid` is zero. A cancelled scan may end without counts.

### Comparing smart preload across two boots

Use the same reader, validated build, profile and detailed logging settings for both boots. Set Kobalt to open books automatically. Open a sideloaded, unprotected EPUB, then close it to save the last book and position. Restart with USB disconnected each time to avoid the connection prompt.

1. On the first boot, tap **More** as soon as Home appears, return to Home and open the same book. Look for `book-preload-skipped` with reason `touch` and `retained_book_hit: false` in the foreground `opening-phases`. If the tap missed the preload window, repeat this boot.
2. On the second boot, leave Home untouched long enough for preload to finish, then open the same book. Confirm that `book-preload-start` and `book-preload-end` with `ready: true` precede `startup-opener`. Check for `retained_book_hit: true` in the foreground `opening-phases`. A disk cache hit alone does not confirm reuse.

Group events by `startup`. For each foreground opening, subtract the `monotonic_ms` of `startup-opener` from that of `reader-shown`. This measures time to the first reading paint. The physical screen refresh can finish later. The foreground `open-end.elapsed_ms` covers only the engine job. Exclude the earlier preload and any installation sample.

## Setting changes

- Normal logging, as in release builds, writes one `setting-changed` event for each reader setting that a user changes.
  - `setting` names the preference key. `previous` and `value` hold the old and new values when they are true/false, numbers or short lowercase choice tokens such as `bold` or `smart`. Other text values, such as font names, are logged by key only, so the log keeps no input text.
  - `restore_defaults` marks changes made by Restore defaults.
  - The open-books-in-Kobalt choice in `config.json` is logged as `open_books_in_kobalt`, with `source` set to `kobalt` for Kobalt's Settings > System or `nickel` for Nickel's settings.
  - The Kobalt Library choice is logged as `standalone_mode`. Kobalt Library also logs `library-tab-added`, `library-tab-tapped`, `library-open-requested` and `library-opened`, and `library-tab-unavailable`, `library-tab-no-layout` or `library-assets-unavailable` when it cannot add the tab or open the library.
  - Manage Kobalt in Nickel's More > Settings logs `kobalt-settings-installed` when it replaces the About row and `kobalt-settings-opened` when it opens. `kobalt-settings-unavailable` names the missing part in `reason`: `row`, `symbols`, `signal`, `dialog` or `factory`.
  - A key that the preferences file did not hold yet is not logged, because the first save of Settings writes every key. A value that Settings corrects while it saves, such as an unavailable font, is logged as a change.
  - While the reader accepts input, it queues events without waiting for the logging worker. When Qt quits, the reader stops accepting input even if the host keeps it visible. The worker finishes pending events before Qt destroys the application.

`desktop.settingChangesLogged` turns on Zen mode, the Zen reading stats and, after a held press leaves Zen mode, Bold reading, and checks that each one is logged once with its old and new value, that unchanged keys are not logged and that no logged value is free text. The Kobo reader-choice event needs a device.

## Filesystem recovery

At startup on Kobo, Kobalt checks the top level of `/mnt/onboard` for `FSCKnnnn.REC`, `FSCKnnnn.nnn` and `FILEnnnn.CHK` files. Each `n` is a digit. Matching ignores case, directories and symbolic links. If any match, `fat-recovery-files` logs one warning with the count, even with detailed diagnostics off. Kobalt does not open or change the files. A file can remain from an earlier repair, so the warning alone cannot date the repair or identify an affected book.

## EPUB recovery

With detailed diagnostics on, the main text scan reports `epub-unlisted-images` when the archive has image files outside the selected package manifest. The event gives the count only. Another rendition can use these files. The page estimate scan reports `epub-xhtml-error` with the line and column when it cannot finish an XML document. A cached result can skip either scan. Neither event blocks reading or includes text or paths from the book.

## Reading position

- On Kobo, `opening-native-progress` compares Nickel’s bookmark with the native baseline from the last local save. Check `same_position`, `newer`, `unread` and `retry_legacy_cfi` to see why Kobalt set `use_native`.
- `opening-position` records the source used for the first frame. A native lookup can fall back to a chapter, the start of the book or the saved local passage (`local-fallback`). Check `recovered` and `saved_matches` before assuming the saved passage still exists in this copy.
- `finish-checkpoint-start` records whether closing the book triggered the question. Compare its one-based `book_page` and `book_pages` with the next `reader-shown`. The latter reports the page on the first paint if the count is available. Both events flag estimated counts. A layout change can move the same passage to another page.
- `finish-checkpoint-end` reports the result of the local save. Kobalt shows the question only after a successful save. `finish-choice` records the answer and the per-book checkbox. Neither event confirms a write to Nickel.

## Crash reports

`model.crash-reports` crashes child processes. Register capture and stack scanning for ARM Linux run only on a Kobo, so read a report on a device after a crash to check them. On Linux, software-generated signals record the sender PID and UID, and synchronous faults record the fault address. Reports cannot capture `SIGKILL`.

Kobo's crash dumper, `hindenburg`, writes its own `stack_NN.log` after a Nickel crash and after a freeze that the `sickel` watchdog ends with `killall -11 nickel`. Its failure reason is `Freeze` for a watchdog kill and `Crash` otherwise, and it adds all thread stacks, the kernel log and the syslog. A Kobalt report with `code: 0` and a root sender is usually that watchdog kill. `model.crash-reports` also checks the startup copy of these logs into `crash-reporting/`. Check a copy on a device after a real crash.

Native position export and save events include a safe `error_code`; native saves also include `mapping_error_code` when mapping failed. Codes identify known errors without recording arbitrary error text. Book checkpoints retain the latest failure under `native_writeback_failure`, including after a successful save. State and session reports remain replacement snapshots, and the event log retains its existing rotation limits.

- Close timeouts and slow native saves have separate events.
  - `exit-save-timeout` records the ordinary close request number and whether local saves or native reading time are pending when the reader offers recovery.
  - In detailed logs, group `nickel-session-save-stage` by process and `job_id`. Each event marks entry to the named stage. Compare `queued` with `worker-start` for the worker queue delay. Compare successive stages on that worker to time the transaction, reading-time update, commit and verification.
  - When available, `thread_cpu_ms` gives cumulative CPU time on the emitting thread. A large elapsed interval with little worker CPU time can include I/O, lock waits or time waiting to be scheduled.
  - Every build, also without detailed logs, writes one `native-save-slow` warning for a Nickel save that took a second or more. It names the `job` and lists each stage with `at_ms`, the time since the save was queued, and `thread_cpu_ms`. `platform.nickel-save-trace` checks it.
  - Detailed logs also write `native-db-connections` once, with the connection, database file and busy timeout that a reading-time transaction of its own uses, on Qt 5.
  - Nickel's event thread runs with idle priority (`SCHED_IDLE`), so a large elapsed interval with little thread CPU time there means it waited for the processor; Kobalt no longer writes there.

## Page-turn diagnostics

- Enable detailed logging before collecting a trace.
  - CI release builds keep verbose logging off by default. It is opt-in at startup through `.adds/kobalt/diagnostics-enabled` or `KOBALT_DIAGNOSTICS=1`, and at runtime through Settings > Debug > Detailed diagnostics, which also writes or removes that file.
  - Direct Kobo builds and diagnostic packages enable it automatically. Builds with verbose logging off do not collect the extra input and operation events.
  - Normal `diagnostics/events.jsonl` and `.previous` files are limited to 128 KiB each.
  - Verbose logs keep the current file and five older files, limited to 16 MiB each (96 MiB total), with the same 128 KiB worker batch size. The older files are `events.jsonl.previous`, then `.previous.2` through `.previous.5`, from newest to oldest.
  - `diagnostics/session-context.json` preserves the latest verbose startup/build and power-observer capabilities independently of event rotation. These files contain no input text or SQL values.
  - Logs use UTC and monotonic milliseconds. Linux also records `boot_ms`, a suspend-inclusive clock. Thread identifiers and `main_thread` distinguish GUI work from worker work.
  - CPU frequency, when available, is sampled on the logging worker with its own `sample_monotonic_ms`; it is not the frequency at the original tap.

- Opening spans separate setup, waiting and first paint.
  - Normal and detailed logs use the [opening batch policy](../validation.md#main-thread-guard) until `reader-shown`. `opening-first-frame` marks the first paint of the loading screen. On Kobo, `opening-logo` records a Hybrid or Fast logo request. Check `release_ms` against the [350 ms deadline](../reader/opening.md). It counts from the first release event in Qt or from handoff if there was no release. The logo event also reports `tap_ms` from the press, or -1 without a recent press. `opening-controls-late` selects the Accurate progress screen after 700 ms from handoff. `opening-slow` selects the progress bar after three seconds in any mode. Measure from the first touch event of the opening tap (`input-acquired` on Qt 5 or `input-driver-read` on Qt 6) through `reader-shown` and verify that the reader accepts a page turn. Neither event measures how long the panel takes to refresh.
  - On Kobo, the `opening-step` values `interface-fonts`, `route`, `publication` and `book-state` mark completed steps before the native progress read. The engine worker logs `open-start` when it starts the opening job. `opening-phases.capture` breaks out page rendering, markup, links, state, position, chapters and page start within `model_load_ms`. It can start before the loading screen paints.
  - In `reader-shown`, `theme_reused` indicates a match with the prepared theme. `theme_root_reset` records whether the root needed its palette applied again. `theme_root_ms` is part of `theme_ms`. `themed_widgets` counts children that needed their theme applied. `build_navigation_ms` covers navigation setup. `build_panels_ms` covers panel attachment. `build_appearance_ms` and `build_settings_ms` cover binding the two panels. `build_refresh_ms` includes polishing new widgets and setting the refresh policy.
  - Opening diagnostics split synchronous presentation setup (`reader-presentation-setup`) from its total asynchronous wait (`reader-presentation-wait`).
  - A nested span, `reader-annotation-presentation`, covers annotation preparation.
  - After the wait, `reader-show` covers the first show with its polish and layout, and `reader-first-paints` covers the deferred paints just before the opening view closes. Where Nickel shows the reader as a page, the page is pushed empty before the reader window is built (`nickel-page-opened`), and the reader is built as its child: a reader that moved into the page after it was built had every widget polished again at each move. That push is part of `window_ms`. `reader-presentation-wait` ends after the annotations are prepared.
  - On a first chapter opening with no saved boundaries or marks, compare `reader-shown`, `neighbours-end`, `main-text-scan` and the first estimate. An immediate menu can release this work before the page paint callback. A turn can stop a scan. Check that the next opening of the same EPUB reuses a completed scan. `retained-layout-release` measures the time to drop secondary layouts at close.
  - `page-estimate-words` and `page-estimate-chapters` separate word counting and chapter-page publication from the estimate steps.
  - These spans use the existing detailed `operation-start` and `operation-end` records. Their durations can overlap; do not add nested durations together.

- Input events show when navigation was delivered and accepted.
  - `input-event` records input source timestamps and whether delivery is spontaneous. Event propagation can produce several entries for one contact.
  - `page-turn-input` records the accepted or rejected navigation, its source press time, direction, page and busy state.
  - Page-turn gestures less than 200 ms after the last accepted navigation are ignored.
  - Source timestamps preserve that interval when GUI work delays delivery; timestamp-free inputs use elapsed delivery time.
  - Ignored gestures do not extend the window. This filter does not cancel a genuine later retry or diagnose an initial stall.

- Render events follow a page through the worker and GUI.
  - `render-end` gives `move_ms` for the appearance, turn or jump and `capture_ms` for the frame, with the steps of the capture in `capture` (`image_ms`, `markup_ms`, `links_ms`, `state_ms`, `position_ms`, `chapters_ms`, and `page_start_ms` for the start of the page and its printed page label).
  - `image_cached` is true when idle work drew the page before the render, and `damage_prepared` when idle work found its changed rectangle.
  - The idle work that prepares the Hybrid switch to the whole book is `Whole-book turn` in `engine-work-start` and `engine-work-end`.
  - `render-queued`, `render-start`, `render-end`, `frame-ready`, `page-paint-start` and `page-turn-painted` trace a render through the worker and GUI. `page-turn-painted` also says with `whole_book` whether the page came from Hybrid's whole-book layout.
  - The `hybrid.swap.*` scenarios require it on the timed turn, so a turn that stayed in the chapter fails instead of being timed as a switch.
  - Normal logging, as in release builds, records only failed renders and failed page animations; `full-flash`, successful `page-animation` results and successful `render-end` lines need detailed diagnostics. Their `render_id` joins the stages.
  - `page-turn-buffered` identifies the existing one-turn queue.
  - `operation-start` and `operation-end` share an `operation_id` and name; an unfinished start can identify work still running when a trace stops.
  - These cover guarded JSON/file work and waits, profile write transactions, background writes, native progress and reading-time writes and display flushes.
  - A transaction span can include a rollback and is not a success report. Existing result events retain save and render failures.

- Display events distinguish flush return from driver completion.
  - On firmware 4, `rotation-blank-skipped` records when the display hook skips the empty mxcfb v2 frame during a quarter turn. It does not measure the physical panel.
  - Display-flush spans end when the native flush returns. This does not establish universal physical panel completion.
  - At either strength, a successful sweep emits `page-animation` after the last send on i.MX or the last submission wait on MediaTek. Neither path waits for the panel to finish.
  - Input delivery timestamps are not physical sensor timestamps unless the platform supplies them.

- With detailed diagnostics on Kobo, `sleep-start`, `sleep-end` and `shutdown-save-start` include `battery_usage`. It contains session totals (`ms` and possibly fractional `points` per activity), `mixed_points`, `charging_ms`, `percent` (−1 when unavailable), `charging` and `fully_charged`. Standby time is part of the foreground activity. Exclude it when adding activity durations. `battery-history-save-failed` reports a failed shutdown save to [battery.sqlite](../storage.md#battery-history).
- The same events and `shutdown-save-complete` include `battery_writes` for the current Nickel process. `attempts`, `failed` and `at_least_100_ms` count completed storage attempts, failures and attempts that took at least 100 ms. `last_us`, `max_us` and `total_us` measure elapsed microseconds on the worker, including opening, committing and closing the database. They include failures and exclude queue time and skipped jobs. Use `shutdown-save-complete` to see the final save. No timer or separate log entry runs for a write.
  - Compare the same device with and without tracking under the same lighting and radio settings. Include idle Home, reading with pauses, explicit sleep and charging. Check suspend entry times and wake sources on MediaTek and i.MX. A simulated clock cannot establish actual power use or wake frequency.

- Normal Kobo logs include Wi-Fi and sleep events even with detailed diagnostics off.
  - `wifi-state` reports the initial radio state and changes to `wifi_enabled` or `wifi_connected`. A connection that predates the observer can be unknown (`null`) until Nickel signals a change. Signal strength updates only affect the indicator.
  - `library-sync-deferred` means Kobalt Library declined a scheduled sync before Nickel requested Wi-Fi. Check that the normal Kobo reader never logs this event.
  - `wifi-request` identifies requests from the Connections switch, KOSync and Nickel's silent connection routine. A request can fail. The silent routine has several callers, so its presence alone cannot identify a sync.
  - On firmware 4, `bluetooth-power` records adapter power from startup across book changes. `power` is 0 for off, 1 for on and 2 for unknown. Unknown keeps Wi-Fi on when a book opens.
  - `wifi-power-saver` records the decision at `sleep`. A true `turned_off` means Kobalt called Nickel. Check `wifi-state` for the actual result. Nickel can report the state change before the call returns. An interactive `wifi-off` wait has no allowance. In the regular firmware 4 reader, `nickel-connection` with `held` true identifies a skipped wake reconnect. Kobalt Library uses this event for its separate Library policy.
  - On [supported firmware 4 builds](kobo.md#pewter-the-fake-nickel), `wifi-idle` reports the ages of Nickel's Wi-Fi and Bluetooth timestamps when a timer crosses its threshold or the reason for skipping a retry changes. `correction_eligible` means Kobalt can check Bluetooth power. A `wifi-retained` event with scope `idle-correction` explains why Kobalt skipped a retry. Nickel can still shut down Wi-Fi on its own. These events require Kobalt to own the correction.
  - `sleep-radio-state` records Wi-Fi, Bluetooth, battery and Nickel sync at sleep and wake. The sleep sample follows the reader's sleep callback so `final_sync_pending` includes the upload it just started. Both samples use the current book's reader, including in Kobalt Library. Bluetooth is unknown without a confirmed reading from that reader's observer. The snapshots do not query the Bluetooth service or start a network connection.
  - On firmware 4, `sleep-wifi-scheduled` marks a late Wi-Fi activation. Kobalt checks after 20 seconds. A `wifi-retained` event with scope `sleep` explains a skipped request. For `nickel-sync`, look for `sleep-wifi-check` after sync finishes. This marks the request for Nickel's permission. Wake, Wi-Fi shutdown, Bluetooth activation or Nickel's own check can cancel the retry. A following `wifi-state` with `wifi_enabled` false confirms radio shutdown. The reason `ota` indicates an update job in either the sleep or idle check.
  - `sleep-summary` pairs a sleep start with the reader's return. Where clocks permit, `elapsed_ms` measures the interval on the boot clock and `suspended_ms` subtracts time on the monotonic clock. A USB return without a sleep start emits `reader-resumed` instead.
  - `nickel_refusals` and `kobalt_refusals` count rejected standby checks. `observed_suspend_writes` counts intercepted `mem` writes in the native power state helper. When there are any, `failed_suspend_writes` counts errors and short writes. Zero observed writes can also mean the optional hook missed the write. Use the clocks to check whether the device suspended.
  - Regular builds include `refusal_reasons` in `sleep-summary` when a check failed. Kobalt counts reasons in memory until wake. A Kobalt hold uses the blocker name, such as `reader-save`. Nickel can report multiple managers in a single rejected check. Each manager counts once per check, so these counts can add up to more than `nickel_refusals`.
  - On Libra 2 firmware 4.38.23852, Nickel's veto handlers check the `powermanager` logging category even when debug logging is off. Kobalt matches the category call to a verified denial path in the handler during `canSuspend` and keeps the observation only if Nickel refuses. A handler can also log when allowing suspend. A `PlugWorkflowManager` veto alone cannot distinguish the cached USB flag from an open USB workflow. `PeriodicSyncScheduler` can veto while waiting for Wi-Fi, before `nickel_syncing` becomes true.
  - `BluetoothManager` identifies the anonymous Bluetooth callback's veto on a verified code path. Kobalt checks the callback once at startup. On matching 4.38, 4.42, 4.45 and 4.46 builds it observes the category call. On matching 5.18, 6.0 and 6.1 builds it observes the result of Nickel's own Bluetooth query at the veto branch. An enabled radio alone does not count as a veto, and the veto does not establish that a remote was connected.
  - `unknown-manager` means Kobalt saw the request but could not identify a vetoing handler. Anonymous callbacks, missing symbols and different logging paths can escape observation. `no-request-observed` means Kobalt did not see the signal. On 4.38.23852 a Qt update in the preceding three seconds can cause this, but missing signal coverage can look the same. `other` counts reasons beyond the fixed storage limit.

- Standby events observe the native power manager.
  - `standby-request` and `standby-resumed` observe Nickel's power-manager signals, separately from the sleep-screen workflow's `sleep-start` and `sleep-end`.
  - `power-observer` reports the available signals and optional native suspend hooks.
  - Native suspend operation spans bracket `suspendDevice` and `suspendDeviceWithAlarm`; entry means a suspend call was attempted, not proof the kernel suspended.
  - Clock differences can corroborate time spent suspended. These events do not report every CPU frequency transition.
  - Each run of rejected standby checks logs `standby-refused` with the first blocking reason. A change of reason or a permitted check logs `standby-refusal-end` with the reason and attempt count. `nickel` means the firmware refused before Kobalt checked. Kobalt reports its own holds, including recent touch, the Disable standby setting, engine work, network sync and pending saves.
  - On Clara BW firmware 4.46.23852, enable Nickel's `powermanager` debug category and run `adb -d shell 'logread | grep -i "will veto suspend"'` after a standby attempt. The message names the manager. `WirelessManager` vetoes when the Wi-Fi interface is up or its enabler is active. `BluetoothManager` vetoes when the adapter's `Powered` property is true, even without a connected device. Kobalt's `bluetooth-status` event reports the radio and connection state that Kobalt sees. The first report can show no connection while Kobalt is still loading the list of connected devices.

- A visible reader refuses standby in `canSuspend` while touch input is recent, on Qt5 and Qt6.
  - The touch read hook records the time of each successful read. On Qt6 it records only this time, without guard acquisitions. The check uses only this timestamp, so it always ends 1 s after the last read.
  - `standby-refused` starts each run of refusals, with `reason` `recent-touch` and `touch_age_ms`. `standby-refusal-end` ends the run, with `attempts`. Refusals inside a run add no events.
  - If the read hook is missing, no touch time is recorded and native behavior remains.
  - `platform.native-lifecycle` and `platform.standby-input` check the window with an injected clock. Hardware validation must establish that a long touch no longer freezes the reader and that standby resumes after it.

- The Qt5 reader guard checks input immediately before Nickel writes `mem` to `/sys/power/state`. It applies only inside a native suspend call while Kobalt has a visible, active reader.
  - It defers that attempt if touch acquisition advanced during preparation, if touch, mouse, key or wheel input is queued in Qt, or if touch acquisition occurred within the last 200 ms.
  - That short acquisition window covers the gap before the driver queues the event; it adds no polling timer.
  - The guard leaves input queued and lets Nickel finish its normal cleanup. It does not replace Nickel's wakeup-count handshake, change the navigation filter, or guard stock reader and sleep-screen suspension.
  - `power-observer.kernel_input_guard` reports the write hook and suspend wrapper, not verified late-input cancellation.
  - If either hook is missing, native behavior remains. If the raw-read hook is missing, the guard keeps the pre-write input checks and allows the native write when input is quiet; a mapping hook can be bypassed by another mod.
  - Late input can cancel an armed Qt5 suspend.
    - On Qt5, late-input cancellation requires a successful numeric wakeup-count write in the same outer attempt. A preparation argument alone does not arm it, and each native `mem` call consumes it.
    - Immediately before the final input check, the guard publishes a cancellation attempt to the input thread.
    - Late acquisition requests `kobalt-input 1000000000` through `/sys/power/wake_lock` before diagnostic work. This one-second timeout uses kernel nanoseconds. The request expires automatically; there is no untimed lock, explicit unlock or idle polling timer.
    - Expiry advances the kernel wakeup count, so the event can still cancel an armed suspend after the timeout.
    - `standby-input-wake-request` records the attempt, acquisition sequence, stage, timeout, result, errno and completion time.
    - The file descriptor is opened before the final guard and retained until process exit. Late acquisition writes through this descriptor before sampling clocks or allocating diagnostic records.
    - These records are distinct from sampled `standby-input-wakeup` counters.
  - Fallbacks and hardware limits apply to late cancellation.
    - Missing or failed count checks, missing raw-read hooks and an unavailable wake-lock file fall back to the pre-write input checks and then allow Nickel’s native write.
    - A failed late request disables only the cancellation bridge until Nickel restarts.
    - Only queued input, acquisition during preparation, acquisition still in progress or acquisition within the quiet window defer reader standby with `EAGAIN`. Stock sleep-screen suspension is unchanged.
    - Opening the file proves availability only. Permission, allocation or lock-count failures can still occur on the first write, and that failure cannot cancel a syscall already in progress.
    - The syscall count and timeout are bounded, but kernel mutexes and allocation can delay the request. Userspace may also freeze before it registers the event.
    - Hardware validation must establish cancellation and later quiet standby; the mitigation does not guarantee closure of the kernel IRQ/freezer race.
  - Normal logging records bounded Qt5 guard evidence without the verbose marker.
    - `standby-input-capabilities` records the read hook, wake-lock probe errno and successful numeric handshake state on the first protected attempt.
    - `standby-input-fallback` records each change of fallback reason or errno, including recovery to `none`; `previous_reason` and `attempts_since_last_event` describe the preceding state and its attempt count. Repeated attempts in the same state add no events.
    - `standby-input-wake-failure` records the first request failure. `standby-input-wake-result` is written only when requests started during that protected call. It records their count and Nickel’s helper result and errno at native return.
    - Input threads increment an atomic counter; the GUI thread queues these records to the existing async writer.
    - A request can finish after native return; its first error is then recorded at a later protected check.
    - If an input thread reads the active attempt before native return clears it but increments the request counter after the return summary samples it, that request is omitted from the count. This is a diagnostic undercount only; any failure remains available to log at a later protected check.
    - These normal events do not log each tap. USB’s diagnostic pause still suppresses all logging.

- Suspend events identify the preparation, input check and write result.
  - `standby-preparation` records the outer native call, whether the reader guard is active, and whether Nickel supplied a numeric saved wakeup count.
  - `standby-wakeup-check` records Nickel's write to `/sys/power/wakeup_count`, including the supplied counter, result and error number. An absent count in the preparation event shows that Nickel can bypass this handshake. These helper events observe Nickel’s existing writes. The separate evidence sampler never reads `/sys/power/wakeup_count`.
  - `input-acquired` records Qt5 acquisition before GUI delivery, with a sequence number, a `touch-read` or `touch-map` stage and no coordinates. A read and its later mapping can each advance this sequence; it is not a contact count.
  - `standby-input-check` records the preparation baseline and queued-input state. `standby-deferred` records the final veto reason.
  - The `kernel-suspend` operation brackets the check and possible state write, so its start alone does not prove suspension was attempted. `kernel-suspend-result` reports Nickel’s helper result and error number after the call returns.
  - Treat `power-write` as the kernel write result: Nickel’s helper can report success after a short write or a failed retry.
  - Within the hooked native call, count-check and sleep-write tracing also cover attempts outside the reader guard, including sleep-screen suspension.
  - These are user-space boundaries, not kernel tracepoints or a verified wakeup-IRQ report. Boot-clock differences across the operation can corroborate actual suspension.
  - Hardware validation must still establish that the guard catches the reported race and that normal standby resumes afterward.
  - The optional Qt Core write hook observes the libc call.
    - The Qt5 and Qt6 suspend diagnostics add an optional hook for the `write` import in Qt Core. It is active only on the thread inside the observed native power helper.
    - `power-write` records the raw byte count, return value, failure errno and monotonic/boot clocks immediately around the libc call.
    - It preserves arguments, return values and errno, including short writes and `EINTR`; it adds no retry.
    - `fd_path_verified` means `/proc/self/fd` identified the expected sysfs path. A false value must not be treated as proof of a suspend write.
    - Records are buffered in fixed thread-local storage and queued after the helper returns. A hang or power loss before return loses those records.
    - `power-write-observation` reports hook availability, captured calls and calls omitted beyond the per-helper limit. No observed call is an instrumentation gap, not proof of a successful or skipped suspend.
    - These remain libc boundaries, not kernel tracepoints.
    - Qt6 uses an observation-only power-helper hook. It never applies the Qt5 input guard. The raw read and write hooks are optional on both firmware lines; `standby-diagnostic-capabilities` reports their installation and the power-helper hook separately.
  - The touchscreen read hook observes acquisition before mapping.
    - `input-driver-read` independently observes successful `read` calls in the firmware touchscreen plugin, before coordinate mapping and GUI delivery.
    - It reports the byte count, descriptor, verified input-device name, monotonic/boot clocks around the read hook, and power-write attempts active at entry and return. It does not collect input payloads or coordinates or retry reads.
    - On Qt5, every successful read in this touchscreen plugin advances the input guard before diagnostic allocation or descriptor inspection, including when diagnostics are disabled. Qt6 remains observation-only. Empty and failed reads pass through without an event.
    - This probe remains useful when another mod replaces the mapping hook and `input-acquired` disappears. Its diagnostic sequence is independent of the guard acquisition sequence.
    - `standby-diagnostic-capabilities.touch_read_hook` reports installation, while actual read events prove execution.
    - On Qt5, exit clocks follow kernel wake registration; `read_exit_after_wake_request` identifies that added work. Neither probe supplies a physical sensor timestamp.
  - Use attempt IDs to correlate the events.
    - The `attempt` field joins preparation, helper results, raw writes and evidence samples.
    - `input-acquired.power_write_attempt` identifies a write active at the mapping hook; zero means no observed write was active. It does not identify a physical sensor timestamp.
    - The Qt5 mitigation keeps the native wakeup-count handshake and navigation filter. Qt6 diagnostics do not install this mitigation.

- The reading power prototype adds `reading-power` to the existing startup, standby preparation and return samples. Compare the attempt, phase, sample clocks and elapsed time. The worker can run after a transition.
  - Online CPUs, CPU 0 policy and frequency requests, residency counters, CPU 0 idle counters and process I/O come from sysfs and procfs. Missing or truncated files leave fields absent. Frequency requests do not measure energy.
  - `reading-tasks` records the task scan time. Its `task_ticks` field maps up to 64 thread IDs to cumulative user plus system ticks. Compare matching IDs within one process. Task names and paths stay out of the log.
  - `wake-reconnect` records the verified firmware 4 caller decision. `wake-retries` reports blocked checks on recovery. `chapter-count-deferred` and `status-poll` identify footer and Book status work.

- Device inventory survives event rotation.
  - At startup, `standby-input-device` records each input event device’s name, event/absolute capabilities, parent driver and wakeup setting when available. It excludes serial, `phys` and `uniq` fields.
  - `session-context.json` retains the driver inventory, hook capabilities and source commit/modified state across event rotation.
  - Driver identity is evidence to inspect, not a hard-coded assumption about the touchscreen.
- Kernel evidence samples record wakeup counters, suspend statistics and selected log messages.
  - At startup, native preparation and native return, a bounded worker sample reads wakeup-source counters, `pm_wakeup_irq` and suspend statistics.
  - It also reads the kernel log without clearing it, retaining only PM, freeze, task-restart and resume-IRQ messages.
  - The filter handles standard printk headers and MediaTek CPU/task prefixes, including the dot prefix captured on Clara BW and the shorter prefix during console suspension. The captured suspend, resume and task-restart lines are regression fixtures. It retains device suspend failures.
  - `standby-kernel-log` reports lines examined, oversized lines, matched messages and candidate lines rejected by the filter.
  - `standby-kernel-rejected` captures only the latest eight rejected PM candidates per sample. Each record keeps at most 256 bytes of the original line and a hex copy of its first 64 bytes, plus the original length, truncation flag and rejection reason. This exposes unknown prefixes and control bytes without collecting the full kernel log.
  - The summary reports captured and omitted candidate counts and whether the prefix expression is valid. Rejected candidates are diagnostic evidence, not confirmed PM messages.
  - Samples can repeat kernel messages; use their original kernel timestamps.
  - The reads never enable debugfs, change kernel settings or read the potentially blocking wakeup-count handshake. Errors, unavailable files, malformed headers and truncated samples are explicit. A missing source or IRQ report does not prove that a wakeup did not happen.
  - The filter also retains active and last-active wakeup-source messages and IRQ-list overflow messages from the Sage/Elipsa kernels. Android-style `last_resume_reason` and `last_suspend_time` files are sampled when available, with the same byte limits and error reporting.
  - Available counters depend on the kernel.
    - `standby-kernel-capabilities` records the kernel release, debugfs mount status and clock availability and survives event rotation in `session-context.json`.
    - The sampler accepts both the older `hit_count` and newer `wakeup_count` table layouts without renaming either counter.
    - When the wakeup table is missing, unreadable or malformed, `standby-input-wakeup` samples bounded power counters from each input device’s nearest counter-bearing parent. It reports missing, malformed and truncated counters.
    - The scope is explicitly kernel-dependent: some 2.6 kernels return the same global count through every device path, so these values do not prove that a particular device caused a wakeup. Sampling never mounts debugfs or changes power settings.
  - Clock fields show the limits of suspend timing.
    - If `CLOCK_BOOTTIME` is unavailable, boot fields remain `-1` and the records include `*_realtime_ms` as an approximate fallback.
    - Realtime fields are `-1` when the boot clock is available.
    - Wall-clock adjustments can change these differences, so do not present them as exact sleep durations. Monotonic time alone excludes suspension on the inspected kernels.
  - Compare samples with the clocks from the events that requested them.
    - Evidence samples run on the logging worker. Compare their actual `sample_monotonic_ms` and `sample_boot_ms` with the request clocks and raw write clocks.
    - File evidence and kernel-log reads include `read_enter_*` and `read_exit_*` clocks to expose a read that spans suspension.
    - Kernel-log reads report the byte limit and unknown completeness: `READ_ALL` drops whole records to fit, so a short read does not prove a complete log.
    - A sample requested at preparation can execute after wake; its phase is a request label, not a guaranteed pre-suspend boundary.
    - At most four samples can wait; `standby-evidence-skipped` reports excess requests.
    - Sampling and logging can affect scheduling and storage timing, so compare positive reproductions and do not interpret a negative run as proof of a fix. The native standby checks do not validate a real firmware hook or physical wakeup.

- Descriptor-exhaustion reports describe failures and open descriptors.
  - `descriptor-exhaustion` is logged as an error in every build when a call that Kobalt makes runs out of file descriptors (`EMFILE` or `ENFILE`): profile database opens, writes and commits, JSON records, book archives, bundled assets and Nickel's database on Kobo.
  - A KOSync transport failure checks by opening `/dev/null` at that moment, because Qt opens network sockets on its own thread.
  - The event lists the open descriptors of the process: the total, files, sockets, pipes, inotify instances and other kinds, and the five most opened files with their counts.
  - System files, mod folders such as Kobalt's profile on Kobo and the files directly in Nickel's `.kobo` folder keep their path. Any other file, including store books under `.kobo/kepub` and imported books on Android, is named by its extension only, so book paths and store IDs stay out of the log.
  - On macOS only the total is reported, because its descriptor list has no link targets.
  - `listed` is false when the list could not be read. The event runs at most once a minute and leaves `errno` unchanged.
  - One descriptor is kept in reserve: the listing and the log write each borrow its slot and take it back at once, so the report works and reaches the log when no descriptors are left. It only sees failures in Kobalt's own calls, not in Nickel's.

- Detailed logging still affects scheduling and can lose events.
  - The caller enqueues small records. JSON formatting, memory/frequency sampling and batched file writes run on the diagnostic worker.
  - Diagnostic state and session JSON reports use background writers. No diagnostic polling timer or per-tap storage sync is added.
  - Warnings, errors and lifecycle flushes retain the existing durability policy.
  - Detailed logging still has allocation and scheduling cost, and a queue overflow or failed write can lose events; a negative reproduction is not proof of healthy hardware timing.

Use the matching package for a reporter run.

1. Install the Qt5 or Qt6 diagnostic ZIP and confirm the diagnostic version in About. The Qt5 package includes late-input mitigation and its failure evidence. The Qt6 package remains diagnostic-only.
2. Read normally until the delayed or doubled turn occurs. Note the approximate time and whether a retry tap was needed.
3. Save the diagnostics promptly through the existing report flow. Include all rotated event files and `session-context.json`.

Include one deliberate sleep/wake check and a later quiet reading interval in the run to compare stock sleep-screen suspension and reader standby.

## Native tile cover capture

The integrated Kobo reader skips the loading cover in Hybrid and Fast. In Accurate it can share an image that Nickel has already decoded for a visible tile. All capture and invalidation hooks must be available. The image can have any aspect ratio, up to 786,432 pixels. The book and image identities must match exactly one visible tile. With no match, a generated placeholder, missing hooks or an ambiguous match, Kobalt tries the book’s `N3_LIBRARY_GRID` file. It rejects files over 128 KiB and images wider or taller than 512 pixels before decoding. A missing, invalid or oversized thumbnail leaves the logo in place. The loading screen never requests `N3_FULL`.

`tile-cover-probe-ready` reports the available hooks. Compare the dimensions and process-local image keys in `tile-cover-probe-assigned` and `tile-cover-probe-snapshot` to check reuse. Neither event identifies the book. A snapshot does not measure a physical refresh.

## Desktop engine monitor

- Hybrid reports when a whole-book layout is ready or refused.
  - `full-document-ready` reports that Hybrid has prepared the whole book, with its page count, cache status and number of pauses. It does not mean that the reader has adopted it.
  - `opening-phases.document_cache_hit` and `full-document-ready.from_cache` describe the parsed document. In both events, `layout_reused` is true only when the opening used cached pages without formatting the text again. A change of typography can keep the parsed document and require new pages. A retained book or a resize does not count as a new disk layout hit. The opening resource counters call these fields `model_cache_hit` and `model_layout_reused`.
  - `full-document-refused` is a warning with the render ID when that document cannot restore the current position. The reader discards it, keeps chapter mode and continues the requested navigation. It does not retry the same build for the same appearance.

Build `kobalt-desktop-tests` and run `ctest --preset mac -R '^desktop.engineMonitor'`. The focused checks cover event pairing, interruption labels, queue and paint timings, memory values, bounded history, pause/clear/close behavior, safe observer lifetime, timeline zoom, rendering slowdown, nested scopes and cancellation during the artificial wait. A Type Tester reading check verifies that real renderer and background events reach the window.

Set `KOBALT_MONITOR_CAPTURE` to an absolute directory under the worktree's `build/screenshots/` when running `desktop.engineMonitorReading` to retain the desktop monitor and reader captures. This development window uses desktop geometry, separate from the reader's e-reader and phone captures. The checks do not establish timing equivalence with Kobo hardware.

Run `desktop.fastConsecutiveChapterJumps` to check that chapter jumps cancel adjacent-page previews during the simulated slowdown. A one-page chapter sits between two long chapters. Only one neighbor can be ready, so Navigate must load at least one preview separately. The test waits for that load to start and checks that the next jump cancels it and keeps Navigate open.

`page-formatting-warning` records the displayed page index and canonical source `position` when its image contains unsupported writing-mode content. It replaces the opening-wide formatting warning and carries no book-text excerpt. The opening phase event no longer reports a layout scan or inspection-cache result.
