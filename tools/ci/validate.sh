#!/bin/bash
# Functional validation in lanes: the recorded native suite on a Mac, the
# native suite in the pinned Linux image, and the Kobo SDK checks. On a machine
# with enough cores the lanes run at the same time and share the cores; on a
# smaller one they run one after another. See doc/validation.md#parallel-validation.
#
#   bash tools/ci/validate.sh [mac|linux-extra|linux|kobo ...]
#
# Performance comparisons need an idle machine. This run registers with the
# evaluation lock, so an evaluation waits for it and it waits for an evaluation.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd -P)
cd "$root"

lanes=("$@")
if [[ ${#lanes[@]} -eq 0 ]]; then
    lanes=(linux kobo)
    [[ $(uname -s) != Darwin ]] || lanes=(mac linux-extra kobo)
fi
paired=0
for lane in "${lanes[@]}"; do
    case "$lane" in
        mac|linux|kobo) ;;
        linux-extra) paired=1 ;;
        *) echo "Unknown lane: $lane (expected mac, linux-extra, linux or kobo)" >&2; exit 2 ;;
    esac
    [[ $lane != mac || $(uname -s) == Darwin ]] || { echo 'The mac lane runs on a Mac only' >&2; exit 2; }
done
if [[ $paired == 1 ]]; then
    if [[ " ${lanes[*]} " != *" mac "* || " ${lanes[*]} " == *" linux "* ]]; then
        echo 'Use linux-extra with mac and without linux' >&2
        exit 2
    fi
    export KOBALT_TEST_ALL_VARIANTS=1
fi

cores=${KOBALT_VALIDATE_CPUS:-$(sysctl -n hw.ncpu 2> /dev/null || getconf _NPROCESSORS_ONLN)}
[[ "$cores" =~ ^[1-9][0-9]*$ ]] || { echo 'KOBALT_VALIDATE_CPUS must be a positive number' >&2; exit 2; }
# The Mac suite alone runs 6 tests at a time. Below 10 cores there is no room
# for the Linux and Kobo lanes beside it, so the lanes take turns.
parallel=${KOBALT_VALIDATE_PARALLEL:-auto}
case "$parallel" in
    auto) [[ $cores -ge 10 ]] && parallel=1 || parallel=0 ;;
    0|1) ;;
    *) echo 'KOBALT_VALIDATE_PARALLEL must be auto, 0 or 1' >&2; exit 2 ;;
esac
# Split the cores with the Mac suite. Only query the engine for container builds.
share=$((cores / 4 > 2 ? cores / 4 : 2))
if [[ " ${lanes[*]} " == *" linux"* || ${KOBALT_BUILD_BACKEND:-} == container ]]; then
    engine_cpus=$("${CONTAINER_ENGINE:-docker}" info --format '{{.NCPU}}' 2> /dev/null || true)
    [[ ! "$engine_cpus" =~ ^[1-9][0-9]*$ || "$engine_cpus" -ge "$share" ]] || share=$engine_cpus
fi

logs="$root/build/validate"
mkdir -p "$logs"

# Hold a build registration for the whole run; see cmake/load-lock.cmake.
# KOBALT_LOAD_DIRECTORY points a test at a scratch lock folder.
# The helper ignores Ctrl-C, so it keeps the registration until this run ends.
exec 3< <(trap '' INT; exec "${CMAKE_COMMAND:-cmake}" "-DROOT=$root" "-DOWNER=$$" \
    "-DLOAD_LOCK_HELD=${KOBALT_LOAD_LOCK_HELD:-}" \
    ${KOBALT_LOAD_DIRECTORY:+"-DKOBALT_LOAD_DIRECTORY=$KOBALT_LOAD_DIRECTORY"} -P cmake/load-lock.cmake)
read -r registered <&3 && [[ "$registered" == registered ]] || { echo 'Cannot register with the evaluation lock' >&2; exit 1; }
# The Kobo builds of the lanes must not register again: an evaluation that
# starts meanwhile waits for this run, and they would wait for it.
export KOBALT_LOAD_LOCK_HELD=1

lane_command() {
    case "$1" in
        mac)
            # A new worktree has no desktop build yet. Configuring finds Qt
            # through CMAKE_PREFIX_PATH; see doc/building.md.
            if [[ ! -d build/desktop-mac ]]; then
                cmake --preset mac || return
            fi
            cmake -DPRESET=mac -P cmake/validation-record.cmake ;;
        linux|linux-extra)
            local mode=all
            [[ $lane != linux-extra ]] || mode=paired
            if [[ $parallel == 1 ]]; then JOBS=${JOBS:-$share} bash tools/ci/native-tests.sh "$mode"
            else bash tools/ci/native-tests.sh "$mode"; fi ;;
        kobo)
            local sdk
            for sdk in qt5 qt6; do
                if [[ $parallel == 1 ]]; then
                    KOBALT_DOCKER_CPUS=${KOBALT_DOCKER_CPUS:-$share} JOBS=${JOBS:-$share} \
                        bash cmake/kobo/build.sh "$sdk" --check || return
                else
                    bash cmake/kobo/build.sh "$sdk" --check || return
                fi
            done ;;
    esac
}

run_lane() {
    local started status
    started=$(date +%s)
    lane_command "$1"
    status=$?
    echo "$1: exit $status after $(($(date +%s) - started)) s"
    return $status
}

echo "Validating ${lanes[*]} on $cores cores, $([[ $parallel == 1 ]] && echo "in parallel, $share jobs per Linux or Kobo lane" || echo "one lane at a time")"
# Each lane runs in its own process group, so that stopping the run stops
# every lane, and build.sh removes its containers.
set -m
pids=()
stop() {
    local pid
    if [[ ${#pids[@]} -gt 0 ]]; then
        for pid in "${pids[@]}"; do kill -TERM -- "-$pid" 2> /dev/null; done
        # Wait for the lanes only: a bare wait would also wait for the lock
        # helper, which waits for this shell.
        wait "${pids[@]}" 2> /dev/null
    fi
    echo 'Stopped' >&2
    exit 130
}
trap stop INT TERM
failed=0
finish() {
    local status
    wait "$1"
    status=$?
    tail -1 "$logs/$2.log"
    [[ $status == 0 ]] || failed=1
    return $status
}
for lane in "${lanes[@]}"; do
    run_lane "$lane" > "$logs/$lane.log" 2>&1 &
    pids+=($!)
    if [[ $parallel == 0 ]]; then
        finish "$!" "$lane"
        status=$?
        # A lane that was interrupted ends the run.
        [[ $status != 130 && $status != 143 ]] || stop
    fi
done
if [[ $parallel == 1 ]]; then
    for i in "${!lanes[@]}"; do finish "${pids[$i]}" "${lanes[$i]}"; done
fi
if [[ $paired == 1 && $failed == 0 ]]; then
    ctest --preset mac --show-only=json-v1 > "$logs/mac-tests.json" &&
        cmake "-DMAC_TESTS=$logs/mac-tests.json" "-DLINUX_TESTS=$logs/linux-tests.json" \
            -P tools/ci/compare-native-tests.cmake || failed=1
fi
[[ $failed == 0 ]] && echo "All lanes passed. Logs: $logs" || echo "A lane failed. Logs: $logs" >&2
exit $failed
