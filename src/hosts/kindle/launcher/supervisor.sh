#!/bin/sh

set -u
APP_DIR=$1
RUN_DIR=$2
runtime=$3
shift 3
framework_stopped=no
qt_runtime=/var/tmp/qtembedded-0-0
qt_snapshot=
pillow_disabled=no
window_held=no
window_pid=
repaint=
child=
indexer=
exit_status=1
volume_held=no
volume_pid=
screensaver_loaded=no
home_uri=app://com.lab126.booklet.home
if [ "${KOBALT_KINDLE_DISPLAY_PROFILE:-}" = colorsoft300 ]; then
    # The legacy Home booklet opens setup on an unregistered Colorsoft.
    home_uri='app://com.lab126.KPPMainApp?view=KPP_HOME'
fi
started_from_scriptlet=${KOBALT_KINDLE_SCRIPTLET:-0}
cd / || exit 1

record_handoff()
{
    # Keep these checkpoints on USB storage so they survive a forced restart.
    printf '%s: %s\n' "$(date -u +%FT%TZ)" "$1" 2>/dev/null >>"$APP_DIR/logs/launcher.log" || :
}

restore_scriptlet_home()
{
    # Stock GUI startup can finish before the Home handler is ready. Firmware
    # without a KPP job registers Home through the stock app manager.
    has_kpp=no
    if status kppmainapp >/dev/null 2>&1; then
        has_kpp=yes
    fi
    attempt=0
    next_request=0
    while [ "$attempt" -lt 120 ]; do
        active_app=$(lipc-get-prop -s -q com.lab126.appmgrd activeApp 2>/dev/null) || active_app=
        if [ -n "$active_app" ]; then
            # The launcher can release the foreground on its own, or the
            # user can already have switched to another stock view.
            case "$active_app" in
                tech.hackerdude.shell_integration.launcher|com.notmarek.shell_integration.launcher) ;;
                *) return 0 ;;
            esac
            if [ "$attempt" -ge "$next_request" ]; then
                if [ "$has_kpp" = no ] || status kppmainapp 2>/dev/null | grep -q 'start/running'; then
                    # Acceptance only queues navigation. Retry if the launcher
                    # still owns the foreground after it has had time to yield.
                    lipc-set-prop -s -q com.lab126.appmgrd start "$1" || :
                    next_request=$((attempt + 5))
                fi
            fi
        fi
        sleep 1
        attempt=$((attempt + 1))
    done
    record_handoff 'Timed out waiting for the scriptlet launcher to release the foreground.'
    return 1
}

has_screensaver()
{
    modules=$(lipc-get-prop -s -q com.lab126.blanket load) || return 2
    for module in $modules; do
        [ "$module" != screensaver ] || return 0
    done
    return 1
}

restore_screensaver()
{
    [ "$screensaver_loaded" = yes ] || return 0
    lipc-set-prop -s -q com.lab126.blanket load screensaver || return 1
    attempts=0
    while [ "$attempts" -lt 50 ]; do
        if has_screensaver; then
            return 0
        else
            [ "$?" != 2 ] || return 1
        fi
        usleep 100000 || return 1
        attempts=$((attempts + 1))
    done
    return 1
}

stop_bridge()
{
    [ -f "$RUN_DIR/bridge.pid" ] || return 0
    bridge_pid=$(cat "$RUN_DIR/bridge.pid")
    case "$bridge_pid" in ''|*[!0-9]*) return 1 ;; esac
    # Do not signal a recycled PID after the helper has already exited.
    if [ "$(readlink "/proc/$bridge_pid/exe" 2>/dev/null)" = "$RUN_DIR/power-bridge" ]; then
        kill -TERM "$bridge_pid" 2>/dev/null || :
        attempts=0
        while kill -0 "$bridge_pid" 2>/dev/null && [ "$attempts" -lt 3 ]; do
            usleep 1000000 || :
            attempts=$((attempts + 1))
        done
        if [ "$(readlink "/proc/$bridge_pid/exe" 2>/dev/null)" = "$RUN_DIR/power-bridge" ]; then
            kill -KILL "$bridge_pid" 2>/dev/null || :
        fi
    fi
}

restore_waveform_mounts()
{
    waveform_restored=yes
    for probe in "$RUN_DIR"/waveform-*; do
        [ -e "$probe" ] || [ -L "$probe" ] || continue
        if [ ! -d "$probe" ] || [ -L "$probe" ]; then
            waveform_restored=no
            echo "Unexpected waveform recovery entry: $probe" >&2
            continue
        fi
        if [ -r /proc/mounts ] && grep -Fq " $probe " /proc/mounts; then
            if ! umount -i "$probe"; then
                waveform_restored=no
                echo "Could not unmount read-only waveform probe: $probe" >&2
                continue
            fi
        fi
        if ! rmdir "$probe"; then
            waveform_restored=no
            echo "Could not remove waveform probe directory: $probe" >&2
        fi
    done
}

remember_qt_runtime()
{
    [ -d "$qt_runtime" ] && [ ! -L "$qt_runtime" ] || return 0
    snapshot=$(stat -c '%d:%i:%u:%a' "$qt_runtime" 2>/dev/null) || return 0
    # Leave shared directories and other users' directories alone.
    case "$snapshot" in
        *:0:700|*:0:2700) qt_snapshot=$snapshot ;;
    esac
}

restore_qt_runtime()
(
    # On 5.14.2, framework.conf copies owner permissions to the group under
    # /var/tmp and sets setgid. Cool Reader's Qt launcher rejects that mode.
    # Pin the directory so a path replacement cannot redirect chmod.
    cd -P "$qt_runtime" 2>/dev/null || exit 0
    identity=${qt_snapshot%:*}
    attempt=0
    while [ "$attempt" -lt 120 ]; do
        # start lab126_gui returns before the framework runs its chmod.
        ready=$(lipc-get-prop -i -q com.lab126.kaf frameworkStarted 2>/dev/null) || ready=
        [ ! -L "$qt_runtime" ] && [ "$qt_runtime" -ef . ] || exit 0
        current=$(stat -c '%d:%i:%u:%a' .) || exit 1
        case "$current" in
            "$identity:2770")
                # Extra leading zeros let GNU chmod clear setgid for mode 700.
                chmod "00${qt_snapshot##*:}" . || exit 1
                exit 0 ;;
            "$qt_snapshot"|"$identity:770") [ "$ready" != 1 ] || exit 0 ;;
            *) exit 0 ;;
        esac
        sleep 1
        attempt=$((attempt + 1))
    done
    exit 1
)

restore_home()
{
    # The supervisor log was copied before USB resumed. Record each failure
    # directly so the launcher log identifies the step that failed.
    if [ "$framework_stopped" = yes ]; then
        record_handoff 'Restoring stock screensaver.'
    fi
    restore_screensaver || record_handoff 'Could not restore stock screensaver.'
    if [ "$pillow_disabled" = yes ]; then
        if [ "$window_held" = yes ]; then
            # Only resume the window manager we paused. If it disappeared,
            # its replacement belongs to the system.
            if ! kill -0 "$window_pid" 2>/dev/null; then
                window_held=no
            elif [ "$(pidof awesome)" = "$window_pid" ] && kill -CONT "$window_pid"; then
                window_held=no
            else
                record_handoff 'Could not resume the Kindle window manager. Launch lock retained.'
            fi
        fi
        lipc-set-prop com.lab126.pillow disableEnablePillow enable ||
            record_handoff 'Could not re-enable Pillow.'
        # Stock still owns its windows. Repaint them after our last direct
        # framebuffer write, even if the foreground app never changed.
        DISPLAY=:0 "$repaint" || record_handoff 'Could not repaint Kindle Home.'
    else
        record_handoff 'Requesting stock GUI startup.'
        if start lab126_gui; then
            record_handoff 'Stock GUI startup accepted.'
            if [ -n "$qt_snapshot" ]; then
                restore_qt_runtime || record_handoff 'Could not restore Qt runtime directory permissions.'
            fi
        else
            record_handoff 'Stock GUI startup failed.'
            echo "Could not restart lab126_gui. Run 'start lab126_gui' from SSH." >&2
            return 1
        fi
    fi
    if [ "$started_from_scriptlet" = 1 ]; then
        restore_scriptlet_home "$home_uri"
    fi
}

stop_indexer()
{
    if [ -n "$indexer" ]; then
        # The importer can finish hours before the reader closes. Only signal
        # a process still owned by this shell, since the PID can be reused.
        if [ "$(ps -o ppid= -p "$indexer" 2>/dev/null | tr -d ' ')" = "$$" ]; then
            kill -TERM "$indexer" 2>/dev/null || :
            attempts=0
            while kill -0 "$indexer" 2>/dev/null && [ "$attempts" -lt 10 ]; do
                usleep 100000 || :
                attempts=$((attempts + 1))
            done
            if [ "$(ps -o ppid= -p "$indexer" 2>/dev/null | tr -d ' ')" = "$$" ]; then
                kill -KILL "$indexer" 2>/dev/null || :
            fi
        fi
        wait "$indexer" 2>/dev/null || :
        indexer=
    fi
}

cleanup()
{
    trap '' HUP INT TERM
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        attempts=0
        while kill -0 "$child" 2>/dev/null && [ "$attempts" -lt 100 ]; do
            usleep 100000 || :
            attempts=$((attempts + 1))
        done
        if kill -0 "$child" 2>/dev/null; then
            echo 'Kobalt did not stop within ten seconds; forcing exit before recovery.' >&2
            kill -KILL "$child" 2>/dev/null || :
        fi
        wait "$child" 2>/dev/null || :
    fi
    stop_indexer
    # Let the scriptlet finish before we resume USB storage and restore Home.
    if [ "$started_from_scriptlet" = 1 ]; then exec 3>&-; fi
    stop_bridge || echo 'Could not inspect the power bridge PID.' >&2
    restore_waveform_mounts
    if [ -f "$RUN_DIR/launcher.log" ]; then
        cat "$RUN_DIR/launcher.log" >>"$APP_DIR/logs/launcher.log" 2>/dev/null || :
    fi
    if [ "$volume_held" = yes ]; then
        if kill -CONT "$volume_pid" 2>/dev/null; then
            volume_held=no
        else
            record_handoff 'Could not resume the USB volume daemon. Launch lock retained.'
        fi
    fi
    # A failed repaint or navigation does not leave a reader running.
    # The next supervisor will recheck stock readiness before taking over.
    if [ "$pillow_disabled" = yes ] || [ "$framework_stopped" = yes ]; then
        restore_home || :
    fi
    [ "$window_held" = no ] || return
    [ "$volume_held" = no ] || return
    if [ "$waveform_restored" != yes ]; then
        record_handoff 'Could not clean up waveform mounts. Launch lock retained.'
        return
    fi
    rm -f "$RUN_DIR/restart-book" "$RUN_DIR/supervisor.sh" "$RUN_DIR/pid" "$RUN_DIR/bridge.pid" "$RUN_DIR/power-bridge" "$RUN_DIR/repaint" "$RUN_DIR/volume.pid" "$RUN_DIR/launcher.log" "$RUN_DIR/screensaver.loaded"
    rmdir "$RUN_DIR" || :
}
terminate()
{
    # The EXIT trap signals the child and waits for its checkpoint.
    exit 143
}
trap cleanup EXIT
trap terminate INT TERM
trap '' HUP
echo "$$" >"$RUN_DIR/pid"

has_reading_memory()
{
    # Leave the 256 MiB models on the framework-stop path. On older kernels
    # without MemAvailable, count only free RAM and inactive file-backed pages.
    awk '
        $1 == "MemTotal:"       { total = $2 }
        $1 == "MemAvailable:"   { available = $2; reported = 1 }
        $1 == "MemFree:"        { free_kib = $2 }
        $1 == "Inactive(file):" { inactive_file = $2 }
        END {
            if (!reported) available = free_kib + inactive_file
            exit !(total > 256 * 1024 && available >= 160 * 1024)
        }
    ' /proc/meminfo
}

check_stock_ui()
{
    state=$(status lab126_gui 2>&1) || { echo "$state" >&2; exit 1; }
    case "$state" in
        *'start/running'*) ;;
        *) echo "Refusing to launch: lab126_gui is not running: $state" >&2; exit 1 ;;
    esac

    # lab126_gui can report running while its framework job is still starting.
    # Stopping it at that point can leave both jobs waiting on each other.
    case "$(status framework 2>/dev/null)" in
        *'/starting'*|*'/pre-start'*|*'/post-start'*|*'/stopping'*|*'/pre-stop'*|*'/post-stop'*)
            echo 'Wait for Kindle Home to finish starting before opening Kobalt.' >&2
            exit 1 ;;
    esac

    # Recheck after dictionary indexing, which can change memory pressure.
    window_pid=
    if [ "${KOBALT_KINDLE_DISPLAY_PROFILE:-}" != colorsoft300 ] && ! has_reading_memory; then
        return 0
    fi
    if [ -z "$repaint" ]; then
        if command -v xrefresh >/dev/null; then
            repaint=xrefresh
        elif [ -x "$RUN_DIR/repaint" ] && DISPLAY=:0 "$RUN_DIR/repaint" --check; then
            repaint="$RUN_DIR/repaint"
        elif [ "${KOBALT_KINDLE_DISPLAY_PROFILE:-}" = colorsoft300 ]; then
            echo "Cannot repaint Kindle Home." >&2
            exit 1
        else
            return 0
        fi
    fi
    window_pid=$(pidof awesome) || window_pid=
    if [ -z "$window_pid" ]; then
        [ "${KOBALT_KINDLE_DISPLAY_PROFILE:-}" != colorsoft300 ] || exit 1
        return 0
    fi
    case "$window_pid" in *[!0-9]*) exit 1 ;; esac
    window_state=$(ps -o stat= -p "$window_pid") || exit 1
    case "$window_state" in ''|*T*|*t*|*Z*|*X*) exit 1 ;; esac
}
check_stock_ui

# Freeze only the current stock volume daemon. It must not unmount USB
# storage while Kobalt still maps its executable, Qt libraries and profile.
volume_state=$(status volumd 2>&1) || { echo "$volume_state" >&2; exit 1; }
case "$volume_state" in
    *'start/running, process '*) volume_pid=${volume_state##*process } ;;
    *) echo "Refusing to launch: volumd is not running: $volume_state" >&2; exit 1 ;;
esac
case "$volume_pid" in ''|*[!0-9]*) echo 'Invalid volumd PID.' >&2; exit 1 ;; esac
# Upstart still reports running when another reader has paused the process.
# Refuse that state rather than taking ownership and later resuming its guard.
volume_process_state=$(ps -o stat= -p "$volume_pid") || exit 1
case "$volume_process_state" in
    ''|*T*|*t*|*Z*|*X*) echo 'Refusing to launch: volumd is stopped or unavailable.' >&2; exit 1 ;;
esac
echo "$volume_pid" >"$RUN_DIR/volume.pid"
KOBALT_KINDLE_USB_NETWORK=$(lipc-get-prop -i -q com.lab126.volumd useUsbForNetwork) || KOBALT_KINDLE_USB_NETWORK=0
export KOBALT_KINDLE_USB_NETWORK
# Record the cleanup obligation before STOP. TERM can arrive immediately
# after the signal, before the shell executes its next assignment.
volume_held=yes
kill -STOP "$volume_pid" || exit 1

# A trial can still use the preferred dictionaries from an earlier import.
if [ -d /mnt/us/documents/dictionaries ]; then
    KOBALT_KINDLE_DICTIONARY_DEFAULTS=$(lipc-get-prop -s -q com.lab126.LocalizationServices dictionaryLanguageData 2>/dev/null) || KOBALT_KINDLE_DICTIONARY_DEFAULTS=
    export KOBALT_KINDLE_DICTIONARY_DEFAULTS
fi
if [ "${KOBALT_KINDLE_DEFER_INDEX:-0}" = 0 ] && [ -d /mnt/us/documents/dictionaries ]; then
    QT_PLUGIN_PATH="$runtime/plugins" LD_LIBRARY_PATH="$runtime/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$runtime/bin/kobalt" --index-kindle-dictionaries /mnt/us/documents/dictionaries "$APP_DIR/data/kindle-dictionaries" 3>&- &
    indexer=$!
    attempts=0
    while kill -0 "$indexer" 2>/dev/null && [ "$attempts" -lt 50 ]; do
        usleep 100000 || exit 1
        attempts=$((attempts + 1))
    done
    if ! kill -0 "$indexer" 2>/dev/null; then
        wait "$indexer" || record_handoff 'Some Kindle dictionaries could not be indexed.'
        indexer=
    fi
    # Home stayed active during the import. Recheck before taking it over.
    check_stock_ui
fi

if has_screensaver; then
    screensaver_loaded=yes
else
    module_status=$?
    [ "$module_status" != 2 ] || { echo 'Cannot inspect stock screensaver modules.' >&2; exit 1; }
fi
echo "$screensaver_loaded" >"$RUN_DIR/screensaver.loaded"

# Capture the stock grip while the window manager still owns the screen.
if [ "${KOBALT_KINDLE_DISPLAY_PROFILE:-}" = zelda300 ]; then
    KOBALT_KINDLE_OASIS_GRIP=$(lipc-get-prop -s -q com.lab126.winmgr accelerometer) ||
        KOBALT_KINDLE_OASIS_GRIP=
    export KOBALT_KINDLE_OASIS_GRIP
fi

stock_ui_running=0
if [ -n "$window_pid" ]; then
    stock_ui_running=1
    pillow_disabled=yes
    lipc-set-prop com.lab126.pillow disableEnablePillow disable || exit 1
    window_held=yes
    kill -STOP "$window_pid" || exit 1
else
    remember_qt_runtime
    # Stopping the framework may signal the KUAL process tree. Ignore TERM until
    # ownership is recorded, as in the upstream Kindle framework-stop launch flow.
    trap '' INT TERM
    if stop lab126_gui; then
        framework_stopped=yes
        # Upstream KOReader waits for the final framework black frame and delayed
        # TERM before restoring its handler and starting a framebuffer client.
        usleep 1250000 || exit 1
    else
        trap terminate INT TERM
        echo 'Could not stop lab126_gui; Kobalt was not started.' >&2
        exit 1
    fi
    trap terminate INT TERM
fi

# Stopping the framework clears the display. A resident Home leaves our first frame intact.
if [ "$started_from_scriptlet" = 1 ] && [ "$framework_stopped" = yes ]; then
    sh "$APP_DIR/launcher/show-loading.sh" || :
fi
run_reader()
{
    assets=${runtime%/runtime/*}/assets
    record_handoff 'Launching Kobalt.'

    # Stock recovery commands must keep their original library environment even
    # when the app cannot execute or its bundled libraries cannot be mapped.
    QT_QPA_PLATFORM=kindle \
    QT_QPA_PLATFORM_PLUGIN_PATH="$runtime/plugins/platforms" \
    QT_PLUGIN_PATH="$runtime/plugins" \
    QT_QPA_FONTDIR="$assets/fonts" \
    LD_LIBRARY_PATH="$runtime/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    KOBALT_KINDLE_STOCK_UI_RUNNING="$stock_ui_running" \
    KOBALT_KINDLE_OTA="${KOBALT_KINDLE_SELECTOR:-}" \
    KOBALT_KINDLE_RESTART="$restart" \
    KOBALT_KINDLE_HOME="$APP_DIR" \
    KOBALT_KINDLE_RUN_DIR="$RUN_DIR" \
    KOBALT_KINDLE_POWER_BRIDGE="$RUN_DIR/power-bridge" \
    "$runtime/bin/kobalt" --assets "$assets" "$@" 3>&- &
    child=$!
    wait "$child"
    exit_status=$?
    child=
    record_handoff "Kobalt exited with status $exit_status."
}

# The selector runs as a short-lived child. Its death before confirmation
# tells the next selection to discard the trial. Keep the supervisor alive
# across failures so its EXIT trap still restores the original stock state.
next_runtime()
(
    loader=$KOBALT_KINDLE_LOADER
    runtime="$APP_DIR/runtime/${runtime##*/}"
    . "$APP_DIR/launcher/runtime.sh" || exit 1
    select_runtime >&2
    printf '%s' "$runtime"
)

prepare_restart()
{
    stop_bridge || return 1
    restore_waveform_mounts
    [ "$waveform_restored" = yes ] || return 1
    rm -f "$RUN_DIR/bridge.pid" || return 1
    cp "$runtime/bin/kobalt-power-bridge" "$RUN_DIR/power-bridge" &&
        chmod 700 "$RUN_DIR/power-bridge"
}

restart=
if [ -n "${KOBALT_KINDLE_LOADER:-}" ] && [ "${KOBALT_KINDLE_SELECTOR:-}" = kindle-v1 ]; then
    restart=available
fi
run_reader "$@"
# Only a clean update close returns 75 and writes the private resume file.
# Retain the launch lock, USB hold and scriptlet pipe. Never replay a restart
# request from the trial or fallback, or reuse the original command line.
if [ "$exit_status" = 75 ] && [ "$restart" = available ] && [ -f "$RUN_DIR/restart-book" ]; then
    stop_indexer
    previous=$runtime
    restart=resume
    exit_status=1
    if runtime=$(next_runtime) && [ "$runtime" != "$previous" ] && prepare_restart; then
        run_reader
    fi
    if [ "$exit_status" != 0 ]; then
        # A confirmed update may already have migrated data. Only the selector
        # can authorize a fallback, and only to the exact previous installation.
        runtime=$previous
        if fallback=$(next_runtime) && [ "$fallback" = "$previous" ] && prepare_restart; then
            record_handoff 'Update failed before confirmation. Restoring previous reader.'
            run_reader
        fi
    fi
fi
exit "$exit_status"
