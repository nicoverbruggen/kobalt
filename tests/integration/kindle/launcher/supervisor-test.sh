#!/bin/sh

# Mock only command boundaries. This exercises the real supervisor and its traps.
set -eu
SUPERVISOR=$(CDPATH='' cd "$(dirname "$0")/../../../../src/hosts/kindle/launcher" && pwd -P)/supervisor.sh
TEST_ROOT=${1:?pass an ignored workspace scratch directory}
mkdir -p "$TEST_ROOT"
TEST_ROOT=$(CDPATH='' cd "$TEST_ROOT" && pwd -P)
TEST_DIR=$(mktemp -d "$TEST_ROOT/supervisor-test.XXXXXX")
sleep 120 &
KINDLE_TEST_VOLUME_PID=$!
sleep 120 &
KINDLE_TEST_WINDOW_PID=$!
export KINDLE_TEST_WINDOW_PID KINDLE_TEST_VOLUME_PID
trap 'kill -CONT "$KINDLE_TEST_WINDOW_PID"; kill -TERM "$KINDLE_TEST_WINDOW_PID"; wait "$KINDLE_TEST_WINDOW_PID" 2>/dev/null || :; kill -CONT "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; kill -TERM "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; wait "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; rm -rf "$TEST_DIR"' EXIT HUP INT TERM
mkdir -p "$TEST_DIR/tools" "$TEST_DIR/app/runtime/kindle-armhf/bin" "$TEST_DIR/app/logs"
export KINDLE_TEST_ROOT="$TEST_DIR"
storage_check=$(dirname "$SUPERVISOR")/check-storage.sh
printf 'root / ext4 rw 0 0\nfsp /mnt/us fuse.fsp rw,noexec 0 0\n' >"$TEST_DIR/mounts"
if sh "$storage_check" /mnt/us/kobalt "$TEST_DIR/mounts"; then
    echo 'Storage check accepted noexec.' >&2; exit 1
fi
# A similarly named sibling is not covered by /mnt/us.
sh "$storage_check" /mnt/user/kobalt "$TEST_DIR/mounts"
printf 'bind /mnt/us/kobalt ext4 rw 0 0\n' >>"$TEST_DIR/mounts"
sh "$storage_check" /mnt/us/kobalt "$TEST_DIR/mounts"
printf 'bind /mnt/us/my\\040app ext4 rw 0 0\n' >>"$TEST_DIR/mounts"
sh "$storage_check" '/mnt/us/my app' "$TEST_DIR/mounts"
: >"$TEST_DIR/mounts"
if sh "$storage_check" /mnt/us/kobalt "$TEST_DIR/mounts"; then
    echo 'Storage check accepted an unknown mount.' >&2; exit 1
fi
cat >"$TEST_DIR/tools/status" <<'EOF'
#!/bin/sh
case "$1" in
    framework) echo "framework ${KINDLE_TEST_FRAMEWORK:-start/running}" ;;
    volumd) echo "volumd start/running, process $KINDLE_TEST_VOLUME_PID" ;;
    kppmainapp)
        [ "${KINDLE_TEST_KPP:-yes}" = yes ] || exit 1
        if [ "$(wc -l <"$KINDLE_TEST_ROOT/home-waits")" -ge "${KINDLE_TEST_KPP_WAIT:-0}" ]; then
            echo 'kppmainapp start/running, process 234'
        else
            echo 'kppmainapp stop/waiting'
        fi ;;
    lab126_gui) echo 'lab126_gui start/running, process 123' ;;
esac
EOF
cat >"$TEST_DIR/tools/pidof" <<'EOF'
#!/bin/sh
[ "$1" = awesome ] && [ "${KINDLE_TEST_NO_WINDOW_MANAGER:-0}" = 0 ] && echo "$KINDLE_TEST_WINDOW_PID"
EOF
cat >"$TEST_DIR/tools/xrefresh" <<'EOF'
#!/bin/sh
[ "$DISPLAY" = :0 ] || exit 1
echo repaint >>"$KINDLE_TEST_ROOT/actions"
exit "${KINDLE_TEST_REPAINT_FAIL:-0}"
EOF
chmod +x "$TEST_DIR/tools/pidof" "$TEST_DIR/tools/xrefresh"
cat >"$TEST_DIR/tools/stop" <<'EOF'
#!/bin/sh
echo stop >>"$KINDLE_TEST_ROOT/actions"
[ "${KINDLE_TEST_STOP_FAIL:-0}" = 0 ]
EOF
cat >"$TEST_DIR/tools/start" <<'EOF'
#!/bin/sh
echo start >>"$KINDLE_TEST_ROOT/actions"
qt="$KINDLE_TEST_ROOT/qtembedded-0-0"
case "${KINDLE_TEST_QT:-}" in
    replace) mv "$qt" "$qt.old"; mkdir "$qt"; chmod 2770 "$qt" ;;
    link) mv "$qt" "$qt.old"; chmod 2770 "$qt.old"; ln -s "$qt.old" "$qt" ;;
    widen) chmod 2770 "$qt" ;;
esac
case "${LD_LIBRARY_PATH:-}" in "$KINDLE_TEST_ROOT/app/runtime/kindle-armhf/lib"*)
    echo 'Stock recovery inherited application libraries.' >&2
    exit 97
esac
[ "${KINDLE_TEST_START_FAIL:-0}" = 0 ]
EOF
cat >"$TEST_DIR/tools/usleep" <<'EOF'
#!/bin/sh
case "$1" in
1250000) echo delay >>"$KINDLE_TEST_ROOT/delays" ;;
100000) sleep 0.001 ;;
*) exit 1 ;;
esac
EOF
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) ;; *) exit 99 ;; esac
[ "$(pwd)" = / ] || exit 98
case "${LD_LIBRARY_PATH:-}" in "$KINDLE_TEST_ROOT/app/runtime/kindle-armhf/lib"*) ;; *) exit 96 ;; esac
case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in
    *T*) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 1 || exit 95 ;;
    *) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 0 || exit 95 ;;
esac
# Direct supervisor runs model an older launch.sh without a slot selector.
test -z "${KOBALT_KINDLE_OTA:-}" || exit 94
echo app >>"$KINDLE_TEST_ROOT/actions"
mkdir "$KOBALT_KINDLE_RUN_DIR/waveform-abandoned"
exit "${KINDLE_TEST_APP_EXIT:-0}"
EOF
chmod +x "$TEST_DIR/tools/status" "$TEST_DIR/tools/start" "$TEST_DIR/tools/stop" "$TEST_DIR/tools/usleep" "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt"
cat >"$TEST_DIR/tools/lipc-get-prop" <<'EOF'
#!/bin/sh
if [ "${KINDLE_TEST_TRACE:-}" = 1 ]; then
    cat "$KINDLE_TEST_ROOT/stock-trace"
    exit 0
fi
case "$4" in
    dictionaryLanguageData) echo 'preferred dictionary' ;;
    frameworkStarted)
        echo check >>"$KINDLE_TEST_ROOT/qt-checks"
        case "${KINDLE_TEST_QT:-}" in
            delayed)
                [ -s "$KINDLE_TEST_ROOT/home-waits" ] || exit 1
                chmod 2770 "$KINDLE_TEST_ROOT/qtembedded-0-0" ;;
            timeout) exit 1 ;;
        esac
        echo 1 ;;
    load) echo "${KINDLE_TEST_MODULES-screensaver langpicker blankwindow}" ;;
    accelerometer) cat "$KINDLE_TEST_ROOT/grip" ;;
    activeApp)
        if [ "$(wc -l <"$KINDLE_TEST_ROOT/home-waits")" -lt "${KINDLE_TEST_ACTIVE_WAIT:-0}" ]; then
            exit 1
        fi
        if [ "$(grep -c '^home$' "$KINDLE_TEST_ROOT/actions")" -ge "${KINDLE_TEST_HOME_REQUESTS:-1}" ]; then
            echo com.lab126.booklet.home
        else
            echo "${KINDLE_TEST_ACTIVE_APP-tech.hackerdude.shell_integration.launcher}"
        fi ;;
    *) echo 1 ;;
esac
EOF
cat >"$TEST_DIR/tools/lipc-set-prop" <<'EOF'
#!/bin/sh
if [ "$1" = com.lab126.pillow ]; then
    echo "$3" >>"$KINDLE_TEST_ROOT/actions"
    if [ "$3" = enable ]; then exit "${KINDLE_TEST_PILLOW_FAIL:-0}"; fi
    exit 0
fi
if [ "$4" = start ]; then
    [ "$3" = com.lab126.appmgrd ] && [ "$5" = "${KINDLE_TEST_HOME_URI:-app://com.lab126.booklet.home}" ] || exit 99
    [ "$(wc -l <"$KINDLE_TEST_ROOT/home-waits")" -ge "${KINDLE_TEST_KPP_WAIT:-0}" ] || exit 98
    echo home >>"$KINDLE_TEST_ROOT/actions"
    exit 0
fi
exit "${KINDLE_TEST_SCREEN_RESTORE_FAIL:-0}"
EOF
# Avoid wall-clock delays while exercising the stock startup wait.
cat >"$TEST_DIR/tools/sleep" <<'EOF'
#!/bin/sh
if [ "$1" = 1 ]; then
    echo wait >>"$KINDLE_TEST_ROOT/home-waits"
else
    PATH=/usr/bin:/bin exec sleep "$@"
fi
EOF
chmod +x "$TEST_DIR/tools/lipc-get-prop" "$TEST_DIR/tools/lipc-set-prop" "$TEST_DIR/tools/sleep"
export PATH="$TEST_DIR/tools:$PATH"

# Redirect the stock filesystem paths so the real launch script can reject
# incompatible runtimes and input/display layouts without starting a supervisor.
mkdir "$TEST_DIR/app/launcher"
cp "$SUPERVISOR" "$(dirname "$SUPERVISOR")/check-model.sh" "$TEST_DIR/app/launcher/"
# Run the shipped scriptlet against a display and launcher with controlled output.
sed "s|/mnt/us/kobalt/launcher|$TEST_DIR/app/launcher|g" "$(dirname "$SUPERVISOR")/Kobalt.sh" >"$TEST_DIR/scriptlet.sh"
sed "s|/mnt/us/libkh/bin/fbink|$TEST_DIR/tools/fbink|g" "$(dirname "$SUPERVISOR")/show-loading.sh" >"$TEST_DIR/app/launcher/show-loading.sh"
cat >"$TEST_DIR/tools/fbink" <<'EOF'
#!/bin/sh
case "$*" in
    "-q -c -g file=/mnt/us/kobalt/launcher/kobalt-splash.png,halign=CENTER,valign=CENTER,w=-2")
        [ "${KINDLE_TEST_NO_IMAGES:-0}" = 0 ] || exit 1
        echo draw >>"$KINDLE_TEST_ROOT/scriptlet-actions" ;;
    "-q -c -m -M Kobalt") echo wordmark >>"$KINDLE_TEST_ROOT/scriptlet-actions" ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$TEST_DIR/tools/fbink"
cat >"$TEST_DIR/app/launcher/launch.sh" <<'EOF'
#!/bin/sh
test "$KOBALT_KINDLE_SCRIPTLET" = 1 || exit 99
echo launch >>"$KINDLE_TEST_ROOT/scriptlet-actions"
echo 'launcher diagnostic' >&2
exit "${KINDLE_TEST_LAUNCH_RESULT:-0}"
EOF
sh "$TEST_DIR/scriptlet.sh" >"$TEST_DIR/scriptlet-output" 2>&1
test ! -s "$TEST_DIR/scriptlet-output"
test "$(cat "$TEST_DIR/scriptlet-actions")" = "$(printf 'draw\nlaunch')"
result=0
KINDLE_TEST_LAUNCH_RESULT=17 sh "$TEST_DIR/scriptlet.sh" >"$TEST_DIR/scriptlet-output" 2>&1 || result=$?
test "$result" = 17
grep -qx 'launcher diagnostic' "$TEST_DIR/scriptlet-output"
KINDLE_TEST_NO_IMAGES=1 sh "$TEST_DIR/scriptlet.sh"
test "$(tail -2 "$TEST_DIR/scriptlet-actions")" = "$(printf 'wordmark\nlaunch')"
# An installation with FBInk only on PATH can also draw after the stock UI stops.
mkdir "$TEST_DIR/path-fbink"
cp "$TEST_DIR/tools/fbink" "$TEST_DIR/path-fbink/fbink"
chmod -x "$TEST_DIR/tools/fbink"
: >"$TEST_DIR/scriptlet-actions"
test -z "$(PATH="$TEST_DIR/path-fbink:$PATH" sh "$TEST_DIR/app/launcher/show-loading.sh")"
test "$(cat "$TEST_DIR/scriptlet-actions")" = draw
printf '#!/bin/sh\nexit 1\n' >"$TEST_DIR/path-fbink/fbink"
test "$(PATH="$TEST_DIR/path-fbink:$PATH" sh "$TEST_DIR/scriptlet.sh")" = Kobalt
chmod +x "$TEST_DIR/tools/fbink"

printf '#!/bin/sh\nexit 0\n' >"$TEST_DIR/app/launcher/check-storage.sh"
sed '/--list/s|"$loader"|"$KINDLE_TEST_ROOT/tools/${loader##*/}"|' "$(dirname "$SUPERVISOR")/runtime.sh" >"$TEST_DIR/app/launcher/runtime.sh"
printf 'G000WL1234567890\n' >"$TEST_DIR/usid"
sed -e 's|/proc/usid|"$KINDLE_TEST_ROOT/usid"|' \
    -e 's|LD_TRACE_LOADED_OBJECTS=1 /usr/bin/lipc-get-prop|KINDLE_TEST_TRACE=1 "$KINDLE_TEST_ROOT/tools/lipc-get-prop"|' \
    -e '/-x "\$loader"/s|"$loader"|"$KINDLE_TEST_ROOT/tools/${loader##*/}"|' \
    -e 's|/var/local/system/userpasswdenabled|"$KINDLE_TEST_ROOT/passcode"|' \
    -e 's|/var/tmp/kobalt-kindle-prototype|"$KINDLE_TEST_ROOT/run"|' \
    "$(dirname "$SUPERVISOR")/launch.sh" >"$TEST_DIR/app/launcher/launch.sh"
cat >"$TEST_DIR/tools/uname" <<'EOF'
#!/bin/sh
echo Linux
EOF
cat >"$TEST_DIR/tools/ld-linux-armhf.so.3" <<'EOF'
#!/bin/sh
test "$1" = --list && test "$2" = "$KINDLE_TEST_ROOT/app/runtime/kindle-armhf/bin/kobalt" || exit 99
echo "${0##*/}" >>"$KINDLE_TEST_ROOT/actions"
exit "${KINDLE_TEST_LOADER_EXIT:-0}"
EOF
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info" <<'EOF'
#!/bin/sh
test "$1" = --preflight && test "$2" = zelda300 || exit 99
echo probe >>"$KINDLE_TEST_ROOT/actions"
exit 1
EOF
printf '#!/bin/sh\nexit 0\n' >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-power-bridge"
chmod +x "$TEST_DIR/tools/uname" "$TEST_DIR/tools/ld-linux-armhf.so.3" \
    "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info" "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-power-bridge"
printf '\t/lib/ld-linux-armhf.so.3 (0x1234)\n' >"$TEST_DIR/stock-trace"
for loader_exit in 1 0; do
    : >"$TEST_DIR/actions"
    if KINDLE_TEST_LOADER_EXIT=$loader_exit sh "$TEST_DIR/app/launcher/launch.sh"; then
        echo 'Launch accepted an incompatible device.' >&2
        exit 1
    fi
    [ ! -e "$TEST_DIR/run" ]
    if [ "$loader_exit" = 1 ]; then
        [ "$(cat "$TEST_DIR/actions")" = ld-linux-armhf.so.3 ]
    else
        [ "$(cat "$TEST_DIR/actions")" = "$(printf 'ld-linux-armhf.so.3\nprobe')" ]
    fi
done

# The same Oasis 3 uses either ABI. Both loaders are installed in this fixture.
cp -R "$TEST_DIR/app/runtime/kindle-armhf" "$TEST_DIR/app/runtime/kindle-softfp"
sed 's/kindle-armhf/kindle-softfp/g' "$TEST_DIR/tools/ld-linux-armhf.so.3" >"$TEST_DIR/tools/ld-linux.so.3"
chmod +x "$TEST_DIR/tools/ld-linux.so.3"
for native_loader in ld-linux.so.3 ld-linux-armhf.so.3; do
    printf '\tlibc.so.6 => /lib/libc.so.6 (0x1000)\n\t/lib/%s (0x2000)\n' "$native_loader" >"$TEST_DIR/stock-trace"
    : >"$TEST_DIR/actions"
    if sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
    test "$(cat "$TEST_DIR/actions")" = "$(printf '%s\nprobe' "$native_loader")"
done

# The candidate must pass the same preflight before any stock service changes.
mkdir -p "$TEST_DIR/app/data" "$TEST_DIR/app/.ota-10/a/runtime"
printf '10 10' >"$TEST_DIR/app/data/.reader-build"
cp -R "$TEST_DIR/app/runtime/kindle-armhf" "$TEST_DIR/app/.ota-10/a/runtime/"
cp "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" "$TEST_DIR/reader"
cp "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info" "$TEST_DIR/probe"
cp "$TEST_DIR/tools/ld-linux-armhf.so.3" "$TEST_DIR/loader"
sed 's|/app/runtime/|/app/.ota-10/a/runtime/|' "$TEST_DIR/loader" >"$TEST_DIR/tools/slot-loader"
sed '/^test /i\
case "$2" in */.ota-10/a/*) exec "$KINDLE_TEST_ROOT/tools/slot-loader" "$@" ;; esac
' "$TEST_DIR/loader" >"$TEST_DIR/tools/ld-linux-armhf.so.3"
chmod +x "$TEST_DIR/tools/slot-loader"
printf '#!/bin/sh\nexit 0\n' >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info"
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
test "$1" = --select-kindle-runtime && test -d "$KINDLE_TEST_ROOT/run" || exit 99
echo select >>"$KINDLE_TEST_ROOT/actions"
echo "${KINDLE_TEST_SELECTION:-trial:10/a}"
EOF
: >"$TEST_DIR/actions"
if sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
test "$(cat "$TEST_DIR/actions")" = "$(printf 'ld-linux-armhf.so.3\nselect\nslot-loader\nprobe')"
test ! -e "$TEST_DIR/run"
: >"$TEST_DIR/actions"
if KINDLE_TEST_SELECTION=../10/a sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
test "$(cat "$TEST_DIR/actions")" = "$(printf 'ld-linux-armhf.so.3\nselect')"
test ! -e "$TEST_DIR/run"
mv "$TEST_DIR/reader" "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt"
mv "$TEST_DIR/probe" "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info"
mv "$TEST_DIR/loader" "$TEST_DIR/tools/ld-linux-armhf.so.3"
rm "$TEST_DIR/app/data/.reader-build"
mv "$TEST_DIR/app/.ota-10" "$TEST_DIR/failed-slot"

# An unknown loader cannot select a runtime, even if both are installed.
echo '/lib/unknown-loader (0x2000)' >"$TEST_DIR/stock-trace"
: >"$TEST_DIR/actions"
if sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
test ! -s "$TEST_DIR/actions"

# A soft-float PW3 keeps its Wario profile.
printf '\t/lib/ld-linux.so.3 => /lib/ld-linux.so.3 (0x1234)\n' >"$TEST_DIR/stock-trace"
sed 's/zelda300/wario300/g' "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt-device-info" >"$TEST_DIR/app/runtime/kindle-softfp/bin/kobalt-device-info"
printf 'G000G11234567890\n' >"$TEST_DIR/usid"
: >"$TEST_DIR/actions"
if sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
test "$(cat "$TEST_DIR/actions")" = "$(printf 'ld-linux.so.3\nprobe')"
chmod -x "$TEST_DIR/tools/ld-linux.so.3"
: >"$TEST_DIR/actions"
if sh "$TEST_DIR/app/launcher/launch.sh"; then exit 1; fi
test ! -s "$TEST_DIR/actions"
test ! -e "$TEST_DIR/run"

# Keep both the stock memory sample and Qt directory inside the fixture.
sed -e 's|/proc/meminfo|"$KINDLE_TEST_ROOT/meminfo"|g' \
    -e 's|/var/tmp/qtembedded-0-0|"$KINDLE_TEST_ROOT/qtembedded-0-0"|g' \
    "$SUPERVISOR" >"$TEST_DIR/supervisor.sh"
SUPERVISOR="$TEST_DIR/supervisor.sh"
: >"$TEST_DIR/meminfo"

# Model SH_Integration's waitpid: it requests Home as soon as the scriptlet exits.
# Use the shipped launch.sh and detached supervisor, with a reader we can close.
cp "$SUPERVISOR" "$TEST_DIR/app/launcher/supervisor.sh"
chmod +x "$TEST_DIR/tools/ld-linux.so.3"
printf '#!/bin/sh\nexit 0\n' >"$TEST_DIR/app/runtime/kindle-softfp/bin/kobalt-device-info"
cat >"$TEST_DIR/app/runtime/kindle-softfp/bin/kobalt" <<'EOF'
#!/bin/sh
test "${KOBALT_KINDLE_OTA:-}" = kindle-v1 || exit 94
touch "$KINDLE_TEST_ROOT/reading"
for attempt in $(seq 1 200); do
    [ ! -e "$KINDLE_TEST_ROOT/reader-exit" ] || exit 0
    sleep 0.02
done
exit 1
EOF
printf 'MemTotal: 514724 kB\nMemAvailable: 262144 kB\n' >"$TEST_DIR/meminfo"
: >"$TEST_DIR/home-waits"
: >"$TEST_DIR/scriptlet-actions"
(KINDLE_TEST_REPAINT_FAIL=1 sh "$TEST_DIR/scriptlet.sh" && touch "$TEST_DIR/scriptlet-returned") &
scriptlet_pid=$!
for attempt in $(seq 1 200); do
    [ ! -e "$TEST_DIR/reading" ] || break
    sleep 0.02
done
test -e "$TEST_DIR/reading"
test ! -e "$TEST_DIR/scriptlet-returned"
test "$(cat "$TEST_DIR/scriptlet-actions")" = draw
# A second launch cannot take the lock away from a running reader.
if sh "$TEST_DIR/app/launcher/launch.sh" 2>"$TEST_DIR/duplicate"; then exit 1; fi
grep -q 'Kobalt is running' "$TEST_DIR/duplicate"
grep -q 'Kobalt is running' "$TEST_DIR/app/logs/launcher.log"
touch "$TEST_DIR/reader-exit"
wait "$scriptlet_pid"
test -e "$TEST_DIR/scriptlet-returned"
wait_for_cleanup()
{
    for attempt in $(seq 1 200); do
        [ -d "$TEST_DIR/run" ] || return 0
        sleep 0.02
    done
    echo 'Finished supervisor left the launch lock behind.' >&2
    return 1
}
wait_for_cleanup
grep -q 'Could not repaint Kindle Home' "$TEST_DIR/app/logs/launcher.log"
# Launch through the real scriptlet again without removing any recovery files.
rm "$TEST_DIR/reading"
sh "$TEST_DIR/scriptlet.sh"
wait_for_cleanup
test -e "$TEST_DIR/reading"
: >"$TEST_DIR/meminfo"

# Hold the same scriptlet pipe and USB lock across an update. A successful
# confirmation forbids a downgrade, even if opening the book then fails.
base="$TEST_DIR/app/runtime/kindle-softfp"
slot="$TEST_DIR/app/.ota-10/a/runtime/kindle-softfp"
mkdir -p "$slot/bin"
cp "$base/bin/kobalt-power-bridge" "$slot/bin/"
sed 's|/app/runtime/|/app/.ota-10/a/runtime/|' "$TEST_DIR/tools/ld-linux.so.3" >"$TEST_DIR/tools/trial-loader"
sed '/^test /i\
case "$2" in */.ota-10/a/*) exec "$KINDLE_TEST_ROOT/tools/trial-loader" "$@" ;; esac
' "$TEST_DIR/tools/ld-linux.so.3" >"$TEST_DIR/tools/with-trial"
mv "$TEST_DIR/tools/with-trial" "$TEST_DIR/tools/ld-linux.so.3"
chmod +x "$TEST_DIR/tools/ld-linux.so.3" "$TEST_DIR/tools/trial-loader"
cat >"$base/bin/kobalt" <<'EOF'
#!/bin/sh
set -eu
cd "$KINDLE_TEST_ROOT"
if [ "$1" = --select-kindle-runtime ]; then
    test -f run/restart-book || exit 0
    if [ -f confirmed ]; then
        echo 10/a
    elif [ ! -f tried ]; then
        touch tried
        echo trial:10/a
    fi
    exit 0
fi
if [ "$KOBALT_KINDLE_RESTART" = resume ]; then
    echo fallback >>restarts
    exit 0
fi
test "$KOBALT_KINDLE_RESTART" = available
echo base >>restarts
printf 'My book.epub' >"$KOBALT_KINDLE_RUN_DIR/restart-book"
exit 75
EOF
cat >"$slot/bin/kobalt-device-info" <<'EOF'
#!/bin/sh
echo probe >>"$KINDLE_TEST_ROOT/restarts"
test "$KINDLE_TEST_UPDATE" != preflight
EOF
cat >"$slot/bin/kobalt" <<'EOF'
#!/bin/sh
set -eu
cd "$KINDLE_TEST_ROOT"
test "$KOBALT_KINDLE_RESTART" = resume
test "$2" = "$KINDLE_TEST_ROOT/app/.ota-10/a/assets"
test "$(cat "$KOBALT_KINDLE_RUN_DIR/restart-book")" = 'My book.epub'
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) ;; *) exit 99 ;; esac
test ! -e scriptlet-returned
echo trial >>restarts
test "$KINDLE_TEST_UPDATE" != crash || exit 134
touch confirmed
case "$KINDLE_TEST_UPDATE" in book) exit 2 ;; repeat) exit 75 ;; esac
exit 0
EOF
chmod +x "$slot/bin/kobalt" "$slot/bin/kobalt-device-info"
for outcome in ok preflight crash book repeat; do
    rm -f "$TEST_DIR/tried" "$TEST_DIR/confirmed" "$TEST_DIR/scriptlet-returned"
    : >"$TEST_DIR/restarts"
    KINDLE_TEST_UPDATE=$outcome sh "$TEST_DIR/scriptlet.sh"
    touch "$TEST_DIR/scriptlet-returned"
    wait_for_cleanup
    case "$outcome" in
        ok) expected="base probe trial" ;;
        preflight) expected="base probe fallback" ;;
        crash) expected="base probe trial fallback" ;;
        book|repeat) expected="base probe trial probe" ;;
    esac
    test "$(paste -sd ' ' "$TEST_DIR/restarts")" = "$expected"
done
mv "$TEST_DIR/app/.ota-10" "$TEST_DIR/completed-slot"

run_case()
{
    mkdir "$TEST_DIR/run"
    cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
    if [ -f "$TEST_DIR/repaint" ]; then cp "$TEST_DIR/repaint" "$TEST_DIR/run/repaint"; fi
    : >"$TEST_DIR/actions"
    : >"$TEST_DIR/delays"
    : >"$TEST_DIR/home-waits"
    : >"$TEST_DIR/app/logs/launcher.log"
    result=0
    env "$@" sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" || result=$?
    kill -0 "$KINDLE_TEST_VOLUME_PID"
    case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) echo 'Volume daemon was not resumed.' >&2; exit 1 ;; esac
}

run_case KINDLE_TEST_FRAMEWORK=start/starting
unset KINDLE_TEST_FRAMEWORK
test "$result" = 1
test ! -e "$TEST_DIR/run"
test ! -s "$TEST_DIR/actions"

# Colorsoft keeps the framework alive and returns Home even after a QPA abort.
for app_exit in 0 134; do
    run_case KINDLE_TEST_HOME_URI='app://com.lab126.KPPMainApp?view=KPP_HOME' KOBALT_KINDLE_SCRIPTLET=1 \
        KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300 KINDLE_TEST_APP_EXIT=$app_exit
    test "$result" = "$app_exit"
    test ! -e "$TEST_DIR/run"
    test "$(cat "$TEST_DIR/actions")" = "$(printf 'disable\napp\nenable\nrepaint\nhome')"
    case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in *T*) exit 1 ;; esac
done
kill -STOP "$KINDLE_TEST_WINDOW_PID"
run_case KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300
test "$result" = 1
test ! -s "$TEST_DIR/actions"
case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in *T*) ;; *) exit 1 ;; esac
kill -CONT "$KINDLE_TEST_WINDOW_PID"

unset KOBALT_KINDLE_DISPLAY_PROFILE KINDLE_TEST_APP_EXIT KOBALT_KINDLE_SCRIPTLET KINDLE_TEST_HOME_URI

# Memory at launch selects the handoff independently of the display profile.
for sample in modern legacy pressured small; do
    case "$sample" in
        modern) printf 'MemTotal: 485604 kB\nMemAvailable: 163840 kB\n' ;;
        legacy) printf 'MemTotal: 500000 kB\nMemFree: 60000 kB\nInactive(file): 110000 kB\n' ;;
        pressured) printf 'MemTotal: 977748 kB\nMemAvailable: 163839 kB\nInactive(file): 400000 kB\n' ;;
        small) printf 'MemTotal: 250000 kB\nMemAvailable: 180000 kB\n' ;;
    esac >"$TEST_DIR/meminfo"
    : >"$TEST_DIR/scriptlet-actions"
    run_case KOBALT_KINDLE_DISPLAY_PROFILE=mtk300 KOBALT_KINDLE_SCRIPTLET=1
    test "$result" = 0
    case "$sample" in
        modern|legacy) test ! -s "$TEST_DIR/scriptlet-actions"; expected=$(printf 'disable\napp\nenable\nrepaint\nhome') ;;
        pressured|small) test "$(cat "$TEST_DIR/scriptlet-actions")" = draw; expected=$(printf 'stop\napp\nstart\nhome') ;;
    esac
    test "$(cat "$TEST_DIR/actions")" = "$expected"
    test ! -e "$TEST_DIR/run"
done

# Exercise firmware without xrefresh even on hosts that have it installed.
saved_supervisor=$SUPERVISOR
sed 's/command -v xrefresh/false/' "$SUPERVISOR" >"$TEST_DIR/no-xrefresh.sh"
SUPERVISOR="$TEST_DIR/no-xrefresh.sh"
cat >"$TEST_DIR/repaint" <<'EOF'
#!/bin/sh
[ "$DISPLAY" = :0 ] || exit 1
case "${1:-}" in
    --check) exit "${KINDLE_TEST_PROBE_FAIL:-0}" ;;
    '') echo repaint >>"$KINDLE_TEST_ROOT/actions"; exit "${KINDLE_TEST_REPAINT_FAIL:-0}" ;;
    *) exit 2 ;;
esac
EOF
chmod +x "$TEST_DIR/repaint"
printf 'MemTotal: 514724 kB\nMemFree: 60000 kB\nInactive(file): 110000 kB\n' >"$TEST_DIR/meminfo"
run_case
test "$result" = 0
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'disable\napp\nenable\nrepaint')"
run_case KINDLE_TEST_NO_WINDOW_MANAGER=1
test "$result" = 0
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')"
run_case KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300 KINDLE_TEST_NO_WINDOW_MANAGER=1
test "$result" = 1
test ! -e "$TEST_DIR/run"
test ! -s "$TEST_DIR/actions"
run_case KINDLE_TEST_PROBE_FAIL=1
test "$result" = 0
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')"
run_case KINDLE_TEST_REPAINT_FAIL=1
test ! -e "$TEST_DIR/run"
grep -q 'Could not repaint Kindle Home' "$TEST_DIR/app/logs/launcher.log"
rm "$TEST_DIR/repaint"
SUPERVISOR=$saved_supervisor
: >"$TEST_DIR/meminfo"
unset KOBALT_KINDLE_DISPLAY_PROFILE KOBALT_KINDLE_SCRIPTLET

# A failed stock overlay request must not skip the remaining recovery steps.
for failure in SCREEN_RESTORE PILLOW; do
    run_case KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300 "KINDLE_TEST_${failure}_FAIL=1"
    test "$result" = 0
    test ! -e "$TEST_DIR/run"
    test "$(cat "$TEST_DIR/actions")" = "$(printf 'disable\napp\nenable\nrepaint')"
    case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in *T*) exit 1 ;; esac
    case "$failure" in
        SCREEN_RESTORE) grep -q 'Could not restore stock screensaver' "$TEST_DIR/app/logs/launcher.log" ;;
        PILLOW) grep -q 'Could not re-enable Pillow' "$TEST_DIR/app/logs/launcher.log" ;;
    esac
done

# A failed CONT leaves an owned process paused. Keep the lock until recovery.
cat >"$TEST_DIR/fail-resume" <<'EOF'
#!/bin/sh
source=$1
shift
kill() {
    if [ "$1" = -CONT ] && [ "$2" = "$blocked_pid" ]; then return 1; fi
    command kill "$@"
}
. "$source"
EOF
for blocked_pid in "$KINDLE_TEST_WINDOW_PID" "$KINDLE_TEST_VOLUME_PID"; do
    mkdir "$TEST_DIR/run"
    cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
    : >"$TEST_DIR/app/logs/launcher.log"
    blocked_pid="$blocked_pid" KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300 sh "$TEST_DIR/fail-resume" \
        "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf"
    test -f "$TEST_DIR/run/supervisor.sh"
    grep -q 'Launch lock retained' "$TEST_DIR/app/logs/launcher.log"
    case "$(ps -o stat= -p "$blocked_pid")" in *T*) ;; *) exit 1 ;; esac
    kill -CONT "$blocked_pid"
    rm -rf "$TEST_DIR/run"
done

# A volume daemon already paused by another reader is not ours to resume.
kill -STOP "$KINDLE_TEST_VOLUME_PID"
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
result=0
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" || result=$?
[ "$result" = 1 ] && [ ! -e "$TEST_DIR/run" ] && [ ! -s "$TEST_DIR/actions" ]
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) ;; *) echo 'Another reader lost its volume guard.' >&2; exit 1 ;; esac
kill -CONT "$KINDLE_TEST_VOLUME_PID"

run_case
[ "$result" = 0 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/delays")" = delay ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
sed 's/^[^ ]*: //' "$TEST_DIR/app/logs/launcher.log" >"$TEST_DIR/handoff"
cat >"$TEST_DIR/expected-handoff" <<'EOF'
Launching Kobalt.
Kobalt exited with status 0.
Restoring stock screensaver.
Requesting stock GUI startup.
Stock GUI startup accepted.
EOF
diff "$TEST_DIR/expected-handoff" "$TEST_DIR/handoff"

# Keep real directory identities and permissions, simulating root ownership on the host.
cat >"$TEST_DIR/tools/stat" <<'EOF'
#!/bin/sh
PATH=/usr/bin:/bin
if [ "$(uname -s)" = Darwin ]; then
    # BSD stat reports special bits separately from the access bits.
    stat -f '%d:%i:0:%Mp%Lp' "$3" | sed 's/:0:0/:0:/'
else
    stat -c '%d:%i:0:%a' "$3"
fi
EOF
chmod +x "$TEST_DIR/tools/stat"
qt="$TEST_DIR/qtembedded-0-0"
qt_mode()
{
    stat -c '%d:%i:%u:%a' "$qt/." | cut -d: -f4
}
mkdir "$qt"
for mode in 700 2700; do
    chmod "00$mode" "$qt"
    run_case KINDLE_TEST_QT=delayed KINDLE_TEST_APP_EXIT=134
    test "$result" = 134
    test ! -e "$TEST_DIR/run"
    test "$(cat "$TEST_DIR/home-waits")" = wait
    test "$(qt_mode)" = "$mode"
done

# The launcher must not follow a link, change a replacement, or privatize a shared directory.
for change in replace link; do
    run_case KINDLE_TEST_QT=$change
    test "$result" = 0
    test "$(qt_mode)" = 2770
    if [ -L "$qt" ]; then unlink "$qt"; else rmdir "$qt"; fi
    mv "$qt.old" "$qt"
    chmod 2700 "$qt"
done
chmod 750 "$qt"
run_case KINDLE_TEST_QT=widen
test "$(qt_mode)" = 2770
chmod 2700 "$qt"
run_case KINDLE_TEST_QT=timeout
test "$result" = 0
test ! -e "$TEST_DIR/run"
grep -q 'Could not restore Qt runtime directory permissions' "$TEST_DIR/app/logs/launcher.log"
: >"$TEST_DIR/qt-checks"
run_case KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300
test "$result" = 0
test ! -s "$TEST_DIR/qt-checks"
rmdir "$qt"
rm "$TEST_DIR/tools/stat"

# Scriptlet recovery waits for KPP, then retries if navigation is asynchronous.
export KOBALT_KINDLE_SCRIPTLET=1 KINDLE_TEST_KPP_WAIT=3 KINDLE_TEST_ACTIVE_WAIT=1 KINDLE_TEST_HOME_REQUESTS=2
run_case
test "$result" = 0
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart\nhome\nhome')"
test "$(wc -l <"$TEST_DIR/home-waits")" -eq 9
unset KINDLE_TEST_KPP_WAIT KINDLE_TEST_ACTIVE_WAIT KINDLE_TEST_HOME_REQUESTS

# Leave a stock app selected by the user alone.
export KINDLE_TEST_ACTIVE_APP=com.lab126.KPPMainApp
run_case
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')"
test ! -s "$TEST_DIR/home-waits"

# Older firmware can hand off through appmgrd without a KPP job.
export KINDLE_TEST_KPP=no KINDLE_TEST_ACTIVE_APP=com.notmarek.shell_integration.launcher
run_case
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart\nhome')"
unset KINDLE_TEST_KPP KINDLE_TEST_ACTIVE_APP

# Missing Home readiness eventually releases the supervisor lock.
export KINDLE_TEST_KPP_WAIT=200
run_case
test "$result" = 0
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')"
test "$(wc -l <"$TEST_DIR/home-waits")" -eq 120
grep -q 'Timed out waiting for the scriptlet launcher' "$TEST_DIR/app/logs/launcher.log"
# Timing out with Home still running must also allow another launch.
run_case KOBALT_KINDLE_DISPLAY_PROFILE=colorsoft300
test ! -e "$TEST_DIR/run"
grep -q 'Timed out waiting for the scriptlet launcher' "$TEST_DIR/app/logs/launcher.log"
unset KOBALT_KINDLE_DISPLAY_PROFILE KOBALT_KINDLE_SCRIPTLET KINDLE_TEST_KPP_WAIT

# Execution can still fail after preflight, for example after a mount change.
chmod -x "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt"
run_case
[ "$result" = 126 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\nstart')" ]
chmod +x "$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt"
export KINDLE_TEST_APP_EXIT=23
run_case
[ "$result" = 23 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
# QPA initialization may abort even after the read-only compatibility checks.
export KINDLE_TEST_APP_EXIT=134
run_case
[ "$result" = 134 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
export KINDLE_TEST_APP_EXIT=23
export KINDLE_TEST_STOP_FAIL=1
run_case
[ "$result" = 1 ] && [ ! -e "$TEST_DIR/run" ]
[ ! -s "$TEST_DIR/delays" ]
[ "$(cat "$TEST_DIR/actions")" = stop ]
export KINDLE_TEST_STOP_FAIL=0 KINDLE_TEST_START_FAIL=1
run_case
test "$result" = 23
test ! -e "$TEST_DIR/run"
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
[ "$(tail -n 1 "$TEST_DIR/app/logs/launcher.log" | sed 's/^[^ ]*: //')" = 'Stock GUI startup failed.' ]

export KINDLE_TEST_START_FAIL=0 KINDLE_TEST_SCREEN_RESTORE_FAIL=1
run_case
test "$result" = 23
test ! -e "$TEST_DIR/run"
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
grep -q 'Could not restore stock screensaver' "$TEST_DIR/app/logs/launcher.log"
# A screensaver module that was absent before launch is not ours to reload.
export KINDLE_TEST_MODULES=
run_case
[ "$result" = 23 ] && [ ! -e "$TEST_DIR/run" ]
unset KINDLE_TEST_MODULES KINDLE_TEST_SCREEN_RESTORE_FAIL

# Interrupt exactly after STOP, before its shell command returns. Recording
# the cleanup obligation afterward would leave the mock daemon frozen.
cat >"$TEST_DIR/interrupt-after-stop" <<'EOF'
#!/bin/sh
source=$1
shift
kill() {
    if command kill "$@"; then
        if [ "$1" = -STOP ]; then command kill -TERM "$$"; fi
        return 0
    fi
    return 1
}
. "$source"
EOF
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
result=0
sh "$TEST_DIR/interrupt-after-stop" "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" || result=$?
[ "$result" = 143 ] && [ ! -e "$TEST_DIR/run" ] && [ ! -s "$TEST_DIR/actions" ]
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) echo 'Interrupted STOP leaked volume ownership.' >&2; exit 1 ;; esac

# An already stopped framework belongs to somebody else.
cat >"$TEST_DIR/tools/status" <<'EOF'
#!/bin/sh
if [ "$1" = volumd ]; then echo "volumd start/running, process $KINDLE_TEST_VOLUME_PID"; exit 0; fi
echo 'lab126_gui stop/waiting'
EOF
run_case
[ "$result" = 1 ] && [ ! -e "$TEST_DIR/run" ]
[ ! -s "$TEST_DIR/actions" ]

# TERM must let the app checkpoint before restoring the framework.
cat >"$TEST_DIR/tools/status" <<'EOF'
#!/bin/sh
if [ "$1" = volumd ]; then echo "volumd start/running, process $KINDLE_TEST_VOLUME_PID"; exit 0; fi
echo 'lab126_gui start/running, process 123'
EOF
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
trap 'echo saved >>"$KINDLE_TEST_ROOT/actions"; exit 0' TERM
case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in
    *T*) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 1 || exit 95 ;;
    *) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 0 || exit 95 ;;
esac
echo app >>"$KINDLE_TEST_ROOT/actions"
while :; do :; done
EOF
export KINDLE_TEST_START_FAIL=0
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" &
supervisor_pid=$!
attempt=0
until [ "$(tail -n 1 "$TEST_DIR/actions")" = app ]; do
    attempt=$((attempt + 1))
    if [ "$attempt" -ge 100 ]; then
        kill -TERM "$supervisor_pid" 2>/dev/null || :
        wait "$supervisor_pid" || :
        echo 'Timed out waiting for test app.' >&2
        exit 1
    fi
    sleep 0.01
done
kill -TERM "$supervisor_pid"
result=0
wait "$supervisor_pid" || result=$?
[ "$result" = 143 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nsaved\nstart')" ]
# A pending trial must see the existing dictionary preference without
# importing files into the profile before confirmation.
mkdir "$TEST_DIR/dictionaries" "$TEST_DIR/run"
sed 's|/mnt/us/documents/dictionaries|"$KINDLE_TEST_ROOT/dictionaries"|g' "$SUPERVISOR" >"$TEST_DIR/run/supervisor.sh"
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
if [ "$1" = --index-kindle-dictionaries ]; then
    touch "$KINDLE_TEST_ROOT/unexpected-index"
    exit 1
fi
test "$KOBALT_KINDLE_DICTIONARY_DEFAULTS" = 'preferred dictionary'
EOF
KOBALT_KINDLE_DEFER_INDEX=1 sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf"
test ! -e "$TEST_DIR/unexpected-index"
test ! -e "$TEST_DIR/run"

# Indexing runs while Home is still active and USB storage is guarded.
mkdir "$TEST_DIR/run"
sed 's|/mnt/us/documents/dictionaries|"$KINDLE_TEST_ROOT/dictionaries"|g' "$SUPERVISOR" >"$TEST_DIR/run/supervisor.sh"
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
[ "$1" = --index-kindle-dictionaries ] || exit 1
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) ;; *) exit 99 ;; esac
trap 'echo interrupted >>"$KINDLE_TEST_ROOT/actions"; exit 0' TERM
echo indexing >>"$KINDLE_TEST_ROOT/actions"
kill -TERM "$PPID"
while :; do :; done
EOF
: >"$TEST_DIR/actions"
result=0
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" || result=$?
test "$result" = 143
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = "$(printf 'indexing\ninterrupted')"
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) exit 1 ;; esac
# A slow import continues in the same process after launch. A normal app
# exit cancels a still-running importer before the volume daemon resumes.
for outcome in finish cancel; do
    mkdir "$TEST_DIR/run"
    sed 's|/mnt/us/documents/dictionaries|"$KINDLE_TEST_ROOT/dictionaries"|g' "$SUPERVISOR" >"$TEST_DIR/run/supervisor.sh"
    cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
if [ "$1" = --index-kindle-dictionaries ]; then
    trap 'echo cancelled >"$KINDLE_TEST_ROOT/import-result"; exit 0' TERM
    echo "$$" >"$KINDLE_TEST_ROOT/import-owner"
    while [ ! -e "$KINDLE_TEST_ROOT/finish-import" ]; do sleep 0.01; done
    echo finished >"$KINDLE_TEST_ROOT/import-result"
else
    kill -0 "$(cat "$KINDLE_TEST_ROOT/import-owner")" || exit 2
    if [ "$KINDLE_TEST_IMPORT" = finish ]; then
        touch "$KINDLE_TEST_ROOT/finish-import"
        while [ ! -e "$KINDLE_TEST_ROOT/import-result" ]; do sleep 0.01; done
    fi
fi
EOF
    KINDLE_TEST_IMPORT="$outcome" sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf"
    case "$outcome" in
        finish) test "$(cat "$TEST_DIR/import-result")" = finished ;;
        cancel) test "$(cat "$TEST_DIR/import-result")" = cancelled ;;
    esac
    test ! -e "$TEST_DIR/run"
    case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) exit 1 ;; esac
    rm -f "$TEST_DIR/import-result" "$TEST_DIR/import-owner" "$TEST_DIR/finish-import"
done
# Use the grip reported after the user turns the Oasis during indexing.
mkdir "$TEST_DIR/run"
sed 's|/mnt/us/documents/dictionaries|"$KINDLE_TEST_ROOT/dictionaries"|g' "$SUPERVISOR" >"$TEST_DIR/run/supervisor.sh"
echo 15 >"$TEST_DIR/grip"
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
if [ "$1" = --index-kindle-dictionaries ]; then
    echo 16 >"$KINDLE_TEST_ROOT/grip"
else
    test "$KOBALT_KINDLE_OASIS_GRIP" = 16
fi
EOF
KOBALT_KINDLE_DISPLAY_PROFILE=zelda300 sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf"
test ! -e "$TEST_DIR/run"
# Refuse to stop a framework that entered a transition during the import.
mkdir "$TEST_DIR/run"
sed 's|/mnt/us/documents/dictionaries|"$KINDLE_TEST_ROOT/dictionaries"|g' "$SUPERVISOR" >"$TEST_DIR/run/supervisor.sh"
cat >"$TEST_DIR/tools/status" <<'EOF'
#!/bin/sh
case "$1" in
    volumd) echo "volumd start/running, process $KINDLE_TEST_VOLUME_PID" ;;
    framework) echo "framework $(cat "$KINDLE_TEST_ROOT/framework")" ;;
    *) echo 'lab126_gui start/running, process 123' ;;
esac
EOF
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
test "$1" = --index-kindle-dictionaries || exit 99
echo indexing >>"$KINDLE_TEST_ROOT/actions"
echo stop/stopping >"$KINDLE_TEST_ROOT/framework"
EOF
: >"$TEST_DIR/actions"
echo start/running >"$TEST_DIR/framework"
result=0
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" || result=$?
test "$result" = 1
test ! -e "$TEST_DIR/run"
test "$(cat "$TEST_DIR/actions")" = indexing
echo start/running >"$TEST_DIR/framework"
# A hung application cannot hold the stock UI and volume daemon forever.
cat >"$TEST_DIR/app/runtime/kindle-armhf/bin/kobalt" <<'EOF'
#!/bin/sh
trap '' TERM
case "$(ps -o stat= -p "$KINDLE_TEST_WINDOW_PID")" in
    *T*) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 1 || exit 95 ;;
    *) test "$KOBALT_KINDLE_STOCK_UI_RUNNING" = 0 || exit 95 ;;
esac
echo app >>"$KINDLE_TEST_ROOT/actions"
while :; do :; done
EOF
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" "$TEST_DIR/app/runtime/kindle-armhf" &
supervisor_pid=$!
attempt=0
until [ "$(tail -n 1 "$TEST_DIR/actions")" = app ]; do
    attempt=$((attempt + 1))
    [ "$attempt" -lt 100 ] || { kill -TERM "$supervisor_pid"; wait "$supervisor_pid" || :; exit 1; }
    sleep 0.01
done
kill -TERM "$supervisor_pid"
result=0
wait "$supervisor_pid" || result=$?
[ "$result" = 143 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) exit 1 ;; esac
echo 'Kindle supervisor checks passed.'
