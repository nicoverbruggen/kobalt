#!/bin/bash
set -euo pipefail
if [[ $# -lt 1 || $# -gt 2 || ! "$1" =~ ^qt[56](-eval|-diagnostic)?$ || ( $# -eq 2 && "$2" != --check ) ]]; then
    echo "Usage: bash cmake/kobo/build.sh qt5|qt6|qt5-eval|qt6-eval|qt5-diagnostic|qt6-diagnostic [--check]" >&2
    exit 2
fi
target=$1
mode=${2:-package}
diagnostics=${KOBALT_VERBOSE_DIAGNOSTICS:-ON}
[[ "$target" != *-diagnostic ]] || diagnostics=ON
[[ "$diagnostics" == ON || "$diagnostics" == OFF ]] || { echo 'KOBALT_VERBOSE_DIAGNOSTICS must be ON or OFF' >&2; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
launcher=$root
source "$root/cmake/build-container.sh"
if [[ "$mode" == --check && -n "${KOBALT_CHECK_SOURCE_ROOT:-}" ]]; then
    [[ -f "$KOBALT_CHECK_SOURCE_ROOT/platforms/kobo/CMakeLists.txt" ]] || { echo 'Invalid check source root' >&2; exit 2; }
    root=$(cd "$KOBALT_CHECK_SOURCE_ROOT" && pwd)
fi
# A check can use another checkout's SDK and provenance.
scripts="$root/cmake"
if [[ ! -f "$scripts/source-info.cmake" ]]; then scripts="$root/platforms"; fi
jobs=${JOBS:-2}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "JOBS must be positive" >&2; exit 2; }
cpus=${KOBALT_DOCKER_CPUS:-}
if [[ -n "$cpus" && ( ! "$cpus" =~ ^[0-9]+(\.[0-9]+)?$ || ! "$cpus" =~ [1-9] ) ]]; then
    echo "KOBALT_DOCKER_CPUS must be a positive number of CPUs" >&2
    exit 2
fi
if [[ "$mode" == --check ]]; then
    build_tests=ON
    load_build_config "$root" KOBALT_UPDATE_API_URL
else
    build_tests=OFF
    load_build_config "$root" KOBALT_UPDATE_API_URL ON
fi
qt=${target%%-*}
variant=default
suffix=-diagnostic
case "$target" in
    *-eval) variant=eval; suffix=-eval ;;
    *-diagnostic) variant=diagnostic ;;
    *) if [[ $diagnostics == OFF ]]; then variant=release; suffix=; fi ;;
esac
archive=Kobalt-nickel-$qt$suffix.zip
source "$launcher/cmake/kobuild.sh"
if [[ $root == "$launcher" ]] && use_kobuild kobo; then
    if [[ $mode == --check ]]; then
        if [[ $diagnostics == ON && $target != *-eval ]] &&
            { [[ -n ${KOBUILD_ARM_RUNNER:-}${KOBUILD_ARM_KERNEL:-} ]] || command -v qemu-arm >/dev/null; }; then
            build_kobuild "${target%%-*}" --check
            exit 0
        fi
    else
        build_kobuild "$target" "$variant" "$archive"
        exit 0
    fi
fi
image=$(sh "$scripts/sdk-image.sh" "${target%%-*}")
engine=${CONTAINER_ENGINE:-docker}
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}')
# Keep this target's shared output locked through package validation recording.
exec 3< <("${CMAKE_COMMAND:-cmake}" "-DROOT=$launcher" "-DOWNER=$$" \
    "-DOUTPUT_DIRECTORY=$root/build/kobo-$target" "-DLOAD_LOCK_HELD=${KOBALT_LOAD_LOCK_HELD:-}" \
    -P "$launcher/cmake/load-lock.cmake")
read -r registered <&3 && [[ "$registered" == registered ]] || { echo 'Cannot lock the build output' >&2; exit 1; }
# A package that completes is recorded for the validation guard.
record() {
    [[ "$mode" == --check ]] || "${CMAKE_COMMAND:-cmake}" "-DMODE=$1" "-DRUN=kobo:$target" "-DDIAGNOSTICS=$diagnostics" \
        "-DKOBALT_PACKAGE_RUN_DIR=$container_run_dir" -P "$scripts/validation-record.cmake" || true
}
info=$("${CMAKE_COMMAND:-cmake}" -P "$scripts/source-info.cmake")
# The shared dependency cache is created on the host, so the host user owns it.
# Containers mount it at one fixed path, the path stored in its CMake files.
cache=$("${CMAKE_COMMAND:-cmake}" -P "$root/dependencies/cache.cmake")
mkdir -p "$cache"
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$scripts/source-info.cmake")
export KOBALT_BUILD_NUMBER
read -r commit modified KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_RESOLVED_VERSION
mkdir -p "$root/build"
# Older comparison checkouts predate the generated table.
if [[ "$root" == "$launcher" || -f "$root/tools/fonts/generate.cpp" ]]; then
    prepare_font_metadata
fi
own_build_container "$root/build/kobo-run.XXXXXX"
record begin
# Ninja cannot detect a newer ZIP copied from the native evaluation build.
if [[ $mode == package && $target == *-eval && -f $root/build/kobo-$target/.native-package ]]; then
    rm -f "$root/build/kobo-$target/$archive" "$root/build/kobo-$target/.native-package"
fi
# Leave CPUs for the rest of the machine: half of the host's, at least two and
# at most what the engine has.
if [[ -z "$cpus" ]]; then
    host_cpus=$(sysctl -n hw.ncpu 2> /dev/null || getconf _NPROCESSORS_ONLN)
    cpus=$((host_cpus / 2 > 2 ? host_cpus / 2 : 2))
    engine_cpus=$("$engine" info --format '{{.NCPU}}' 2> /dev/null || true)
    [[ ! "$engine_cpus" =~ ^[1-9][0-9]*$ || "$engine_cpus" -ge "$cpus" ]] || cpus=$engine_cpus
fi
"$engine" run "${build_options[@]}" --init --cpus "$cpus" --cidfile "$container_run_dir/container.cid" --user "$(id -u):$(id -g)" -e KOBALT_BUILD_NUMBER -e HOME=/tmp -e KOBALT_RESOLVED_VERSION -e KOBALT_UPDATE_TEST_SERVER -e KOBALT_UPDATE_API_URL \
    -e KOBALT_CONTAINER_BUILD_ORIGIN -e KOBALT_BUILD_TESTS="$build_tests" \
    --volume "$root:/work" \
    --volume "$cache:/dependency-cache" \
    --workdir /work "$image" bash -euc '
        if [[ ! -f /work/CMakePresets.json && -f /work/platforms/kobo/CMakePresets.json ]]; then
            cd /work/platforms/kobo
        fi
        started=$SECONDS
        cmake --preset "$1" -DKOBALT_BUILD_TESTS="$KOBALT_BUILD_TESTS" \
            -DKOBALT_SDK_ID="$5" -DKOBALT_DEPENDENCY_JOBS="$2" -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" -DKOBALT_COMMIT="$3" -DKOBALT_COMMIT_MODIFIED="$4" \
            -DKOBALT_VERBOSE_DIAGNOSTICS="$6" -DKOBALT_DEPENDENCY_CACHE=/dependency-cache \
            -DKOBALT_UPDATE_TEST_SERVER="${KOBALT_UPDATE_TEST_SERVER:-OFF}"
        echo "Configure: $((SECONDS - started)) seconds"
        started=$SECONDS
        if [[ "$7" == --check ]]; then
            cmake --build --preset "$1" --target kobalt kobo-tests --parallel "$2"
            echo "Compile and link check: $((SECONDS - started)) seconds"
            started=$SECONDS
            ctest --test-dir "/work/build/kobo-$1" --output-on-failure
            echo "Adapter tests: $((SECONDS - started)) seconds"
        else
            cmake --build --preset "$1" --target check-package --parallel "$2"
            echo "Build and package: $((SECONDS - started)) seconds"
        fi
    ' kobalt-build "$target" "$jobs" "$commit" "$modified" "$sdk_id" "$diagnostics" "$mode"
record record
if [[ "$mode" == package ]]; then
    cmake -P "$scripts/export-package.cmake" "$root" "$root/build/kobo-$target/$archive" \
        "kobo-$qt" "$KOBALT_BUILD_NUMBER" "$variant" "$commit" "$modified"
fi
