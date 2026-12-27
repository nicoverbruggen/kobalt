#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
[[ ${KOBALT_DEVICE_EVAL:-OFF} == ON || ${KOBALT_DEVICE_EVAL:-OFF} == OFF ]] || exit 2
if [[ -n ${KOBALT_READER_TRIAL_CA:-} ]]; then
    echo 'Reader trials require the native PocketBook build.' >&2
    exit 2
fi
target=${1:?Expected pocketbook or pocketbook-armhf}
case "$target" in
    pocketbook) image=${KOBALT_POCKETBOOK_SDK_IMAGE:-$(sh "$root/cmake/sdk-image.sh" pocketbook)} ;;
    pocketbook-armhf) image=${KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE:-$(sh "$root/cmake/sdk-image.sh" pocketbook-armhf)} ;;
    *) exit 2 ;;
esac
export DOCKER_CONFIG=${DOCKER_CONFIG:-"$root/build/pocketbook-sdk/docker-config"}
mkdir -p "$DOCKER_CONFIG"
jobs=${JOBS:-2}
source "$root/cmake/build-container.sh"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
load_build_config "$root" KOBALT_READER_UPDATE_URL
engine=${CONTAINER_ENGINE:-docker}
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}') || {
    echo "PocketBook SDK image is unavailable locally: $image. Build it in kobuild or pull the prepared image." >&2; exit 1;
}
cache=$("${CMAKE_COMMAND:-cmake}" -P "$root/dependencies/cache.cmake")
mkdir -p "$cache" "$root/build"
prepare_font_metadata
own_build_container "$root/build/pocketbook-run.XXXXXX"
"$engine" run "${build_options[@]}" --cidfile "$container_run_dir/container.cid" --platform linux/amd64 --init \
    --label kobalt.purpose=pocketbook-app --user "$(id -u):$(id -g)" -e KOBALT_READER_UPDATE_URL -e KOBALT_BUILD_NUMBER -e KOBALT_RESOLVED_VERSION -e HOME=/tmp \
    -e JOBS="$jobs" -e CMAKE_BUILD_PARALLEL_LEVEL="$jobs" -e KOBALT_CONTAINER_BUILD_ORIGIN \
    -e KOBALT_DEVICE_EVAL="${KOBALT_DEVICE_EVAL:-OFF}" \
    -e KOBALT_SOURCE_COMMIT -e KOBALT_SOURCE_MODIFIED -e KOBALT_SDK_ID="$sdk_id" \
    -v "$root:/work" -v "$cache:/dependency-cache" \
    --workdir /work "$image" bash -euc '
        target=$1
        build="/work/build/$target"
        if [[ $KOBALT_DEVICE_EVAL == ON ]]; then build="/work/build/eval-device/$target"; fi
        cmake --preset "$target" -B "$build" -DCMAKE_INSTALL_PREFIX="$build/package" \
            -DKOBALT_DEVICE_EVAL="$KOBALT_DEVICE_EVAL" -DKOBALT_DEPENDENCY_JOBS="$JOBS" \
            -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_SDK_ID="$KOBALT_SDK_ID" \
            -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" -DKOBALT_COMMIT="$KOBALT_SOURCE_COMMIT" -DKOBALT_COMMIT_MODIFIED="$KOBALT_SOURCE_MODIFIED"
        cmake --build "$build" --parallel "$JOBS"
        cmake "-DPATHS=$build/package" -P /work/cmake/cleanup.cmake
        cmake --install "$build"
        cmake -DBUILD="$build" -DTARGET="$target" -P /work/cmake/pocketbook/package.cmake
        if [[ $KOBALT_DEVICE_EVAL == ON ]]; then touch "$build/package/device-eval"; fi
    ' kobalt-pocketbook "$target"
