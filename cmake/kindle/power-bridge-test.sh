#!/usr/bin/env bash
set -euo pipefail
[[ $(uname -s) == Linux && $# == 1 ]] || { echo 'Run this check in the Linux verification container with an ignored scratch root.' >&2; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"
scratch=$(mktemp -d "$1/power-bridge.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
trap 'exit 143' TERM
trap 'exit 130' INT
cc -std=c11 -Wall -Wextra -Werror -O2 "$root/src/hosts/kindle/power_bridge.c" -ldl -o "$scratch/bridge"
cc -std=c11 -Wall -Wextra -Werror -shared -fPIC "$root/tests/integration/kindle/power_bridge_test.c" -pthread -o "$scratch/liblipc.so.1"
export LD_LIBRARY_PATH="$scratch"
{ sleep 0.2; } | timeout --kill-after=1s 3s "$scratch/bridge" >"$scratch/output" 2>"$scratch/errors"
[[ $(grep -c '^defer:2$' "$scratch/errors") == 2 ]] || { cat "$scratch/errors" >&2; echo 'Suspend deferral repeated within one sleep cycle.' >&2; exit 1; }
[[ $(grep -c '^readyToSuspend$' "$scratch/output") == 3 ]]
grep -q '^ready$' "$scratch/output"
grep -q '^closed$' "$scratch/errors"
{ sleep 0.2; } | timeout --kill-after=1s 3s env KOBALT_KINDLE_STOCK_UI_RUNNING=1 FAKE_STOCK_RUNNING=1 "$scratch/bridge" >"$scratch/output" 2>"$scratch/errors"
grep -q '^ready$' "$scratch/output"
grep -q '^outOfScreenSaver$' "$scratch/output"
for failure in FAKE_DUPLICATE FAKE_SUBSCRIBE_FAIL; do
    result=0
    timeout --kill-after=1s 3s env "$failure=1" "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors" || result=$?
    [[ $result == 1 ]] && ! grep -q '^ready$' "$scratch/output" || { cat "$scratch/errors" >&2; exit 1; }
    if [[ $failure != FAKE_DUPLICATE ]]; then grep -q '^closed$' "$scratch/errors"; fi
done
timeout --kill-after=1s 3s env FAKE_UNLOAD_FAIL=1 "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors"
grep -q '^ready$' "$scratch/output"
if grep -q '^unload:' "$scratch/errors"; then
    echo 'The bridge requested unload for an absent overlay.' >&2
    exit 1
fi
timeout --kill-after=1s 3s env FAKE_OVERLAY_PRESENT=1 "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors"
grep -q '^ready$' "$scratch/output"
grep -q '^unload:splash$' "$scratch/errors"
result=0
timeout --kill-after=1s 7s env FAKE_UNLOAD_FAIL=1 FAKE_OVERLAY_PRESENT=1 "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors" || result=$?
[[ $result == 1 ]] && ! grep -q '^ready$' "$scratch/output" || { cat "$scratch/errors" >&2; exit 1; }
grep -q '^unload:splash$' "$scratch/errors"
grep -q '^Stock screen overlays did not unload$' "$scratch/errors"
echo 'Power bridge callback delivery, bounded sleep deferral and startup failure checks passed.'
