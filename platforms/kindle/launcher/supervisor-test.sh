#!/bin/sh

# Mock only command boundaries. This exercises the real supervisor and its traps.
set -eu
SUPERVISOR=$(CDPATH='' cd "$(dirname "$0")" && pwd -P)/supervisor.sh
TEST_ROOT=${1:?pass an ignored workspace scratch directory}
mkdir -p "$TEST_ROOT"
TEST_ROOT=$(CDPATH='' cd "$TEST_ROOT" && pwd -P)
TEST_DIR=$(mktemp -d "$TEST_ROOT/supervisor-test.XXXXXX")
sleep 120 &
KINDLE_TEST_VOLUME_PID=$!
export KINDLE_TEST_VOLUME_PID
trap 'kill -CONT "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; kill -TERM "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; wait "$KINDLE_TEST_VOLUME_PID" 2>/dev/null || :; rm -rf "$TEST_DIR"' EXIT HUP INT TERM
mkdir -p "$TEST_DIR/tools" "$TEST_DIR/app/bin" "$TEST_DIR/app/logs"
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
cat >"$TEST_DIR/tools/stop" <<'EOF'
#!/bin/sh
echo stop >>"$KINDLE_TEST_ROOT/actions"
[ "${KINDLE_TEST_STOP_FAIL:-0}" = 0 ]
EOF
cat >"$TEST_DIR/tools/start" <<'EOF'
#!/bin/sh
echo start >>"$KINDLE_TEST_ROOT/actions"
case "${LD_LIBRARY_PATH:-}" in "$KINDLE_TEST_ROOT/app/lib"*)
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
cat >"$TEST_DIR/app/bin/kobalt" <<'EOF'
#!/bin/sh
case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) ;; *) exit 99 ;; esac
[ "$(pwd)" = / ] || exit 98
case "${LD_LIBRARY_PATH:-}" in "$KINDLE_TEST_ROOT/app/lib"*) ;; *) exit 96 ;; esac
echo app >>"$KINDLE_TEST_ROOT/actions"
mkdir "$KOBALT_KINDLE_RUN_DIR/waveform-abandoned"
exit "${KINDLE_TEST_APP_EXIT:-0}"
EOF
chmod +x "$TEST_DIR/tools/status" "$TEST_DIR/tools/start" "$TEST_DIR/tools/stop" "$TEST_DIR/tools/usleep" "$TEST_DIR/app/bin/kobalt"
cat >"$TEST_DIR/tools/lipc-get-prop" <<'EOF'
#!/bin/sh
case "$4" in
    load) echo "${KINDLE_TEST_MODULES-screensaver langpicker blankwindow}" ;;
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
if [ "$4" = start ]; then
    [ "$3" = com.lab126.appmgrd ] && [ "$5" = app://com.lab126.booklet.home ] || exit 99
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

run_case()
{
    mkdir "$TEST_DIR/run"
    cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
    : >"$TEST_DIR/actions"
    : >"$TEST_DIR/delays"
    : >"$TEST_DIR/home-waits"
    : >"$TEST_DIR/app/logs/launcher.log"
    result=0
    sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" || result=$?
    kill -0 "$KINDLE_TEST_VOLUME_PID"
    case "$(ps -o stat= -p "$KINDLE_TEST_VOLUME_PID")" in *T*) echo 'Volume daemon was not resumed.' >&2; exit 1 ;; esac
}

# A volume daemon already paused by another reader is not ours to resume.
kill -STOP "$KINDLE_TEST_VOLUME_PID"
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
result=0
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" || result=$?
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
unset KOBALT_KINDLE_SCRIPTLET KINDLE_TEST_KPP_WAIT

# Execution can still fail after preflight, for example after a mount change.
chmod -x "$TEST_DIR/app/bin/kobalt"
run_case
[ "$result" = 126 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\nstart')" ]
chmod +x "$TEST_DIR/app/bin/kobalt"
export KINDLE_TEST_APP_EXIT=23
run_case
[ "$result" = 23 ] && [ ! -e "$TEST_DIR/run" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
export KINDLE_TEST_STOP_FAIL=1
run_case
[ "$result" = 1 ] && [ ! -e "$TEST_DIR/run" ]
[ ! -s "$TEST_DIR/delays" ]
[ "$(cat "$TEST_DIR/actions")" = stop ]
export KINDLE_TEST_STOP_FAIL=0 KINDLE_TEST_START_FAIL=1
run_case
[ "$result" = 23 ] && [ -f "$TEST_DIR/run/supervisor.sh" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
[ "$(tail -n 1 "$TEST_DIR/app/logs/launcher.log" | sed 's/^[^ ]*: //')" = 'Stock GUI startup failed.' ]
rm -rf "$TEST_DIR/run"

export KINDLE_TEST_START_FAIL=0 KINDLE_TEST_SCREEN_RESTORE_FAIL=1
run_case
[ "$result" = 23 ] && [ -f "$TEST_DIR/run/supervisor.sh" ]
[ "$(cat "$TEST_DIR/actions")" = "$(printf 'stop\napp\nstart')" ]
rm -rf "$TEST_DIR/run"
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
sh "$TEST_DIR/interrupt-after-stop" "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" || result=$?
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
cat >"$TEST_DIR/app/bin/kobalt" <<'EOF'
#!/bin/sh
trap 'echo saved >>"$KINDLE_TEST_ROOT/actions"; exit 0' TERM
echo app >>"$KINDLE_TEST_ROOT/actions"
while :; do :; done
EOF
export KINDLE_TEST_START_FAIL=0
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" &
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
# A hung application cannot hold the stock UI and volume daemon forever.
cat >"$TEST_DIR/app/bin/kobalt" <<'EOF'
#!/bin/sh
trap '' TERM
echo app >>"$KINDLE_TEST_ROOT/actions"
while :; do :; done
EOF
mkdir "$TEST_DIR/run"
cp "$SUPERVISOR" "$TEST_DIR/run/supervisor.sh"
: >"$TEST_DIR/actions"
sh "$TEST_DIR/run/supervisor.sh" "$TEST_DIR/app" "$TEST_DIR/run" &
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
