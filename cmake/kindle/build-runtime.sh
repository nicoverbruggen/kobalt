#!/usr/bin/env bash
set -euo pipefail
if [[ $# -ne 0 ]]; then echo "Usage: bash cmake/kindle/build-runtime.sh" >&2; exit 2; fi
root=$(cd "$(dirname "$0")/../.." && pwd)
[[ ${KOBALT_DEVICE_EVAL:-OFF} == ON || ${KOBALT_DEVICE_EVAL:-OFF} == OFF ]] || exit 2
source "$root/cmake/kindle/target.sh"
if [[ $target == kindle-softfp ]]; then
    image=${KOBALT_KINDLE_SOFTFP_SDK_IMAGE:-$(sh "$root/cmake/sdk-image.sh" kindle-softfp)}
else
    image=${KOBALT_KINDLE_SDK_IMAGE:-$(sh "$root/cmake/sdk-image.sh" kindle)}
fi
export DOCKER_CONFIG=${DOCKER_CONFIG:-"$root/build/kindle-sdk/docker-config"}
mkdir -p "$DOCKER_CONFIG"
jobs=${JOBS:-2}
source "$root/cmake/build-container.sh"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
load_build_config "$root" KOBALT_READER_UPDATE_URL
engine=${CONTAINER_ENGINE:-docker}
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}') || {
    echo "Kindle SDK image is unavailable locally: $image. Build it in kobuild or pull it first." >&2; exit 1;
}
info=$("${CMAKE_COMMAND:-cmake}" -P "$root/cmake/source-info.cmake")
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/cmake/source-info.cmake")
export KOBALT_BUILD_NUMBER
read -r commit modified KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_RESOLVED_VERSION
cache=$("${CMAKE_COMMAND:-cmake}" -P "$root/dependencies/cache.cmake")
mkdir -p "$cache" "$root/build"
prepare_font_metadata
own_build_container "$root/build/kindle-run.XXXXXX"
"$engine" run "${build_options[@]}" --cidfile "$container_run_dir/container.cid" --platform linux/amd64 --init \
    --label kobalt.purpose=kindle-app --user "$(id -u):$(id -g)" -e KOBALT_READER_UPDATE_URL -e KOBALT_BUILD_NUMBER -e KOBALT_RESOLVED_VERSION -e HOME=/tmp \
    -e KOBALT_DEVICE_EVAL="${KOBALT_DEVICE_EVAL:-OFF}" \
    -e target="$target" -e JOBS="$jobs" -e CMAKE_BUILD_PARALLEL_LEVEL="$jobs" -e KOBALT_CONTAINER_BUILD_ORIGIN \
    -e KOBALT_KINDLE_QT=/sdk/qt -e KOBALT_KINDLE_QT_HOST=/sdk/qt-host \
    -e KOBALT_SOURCE_COMMIT="$commit" -e KOBALT_SOURCE_MODIFIED="$modified" -e KOBALT_SDK_ID="$sdk_id" \
    -v "$root:/work" -v "$cache:/dependency-cache" \
    --workdir /work "$image" bash -euc '
        case "$target:$CROSS_TC" in
            kindle:arm-kindlehf-linux-gnueabihf|kindle-softfp:arm-kindlepw2-linux-gnueabi) ;;
            *) echo "Wrong SDK compiler $CROSS_TC for $target" >&2; exit 1 ;;
        esac
        if [[ $KOBALT_DEVICE_EVAL == ON ]]; then target="eval-device/$target"; fi
        mkdir -p /work/build/$target
        exec 9>/work/build/$target/application.lock
        flock -n 9 || { echo "Kindle output is already in use" >&2; exit 1; }
        cmake --preset kindle -B "/work/build/$target" -DCMAKE_INSTALL_PREFIX="/work/build/$target/package/kobalt" -DKOBALT_DEPENDENCY_JOBS="$JOBS" \
            -DKOBALT_DEVICE_EVAL="$KOBALT_DEVICE_EVAL" \
            -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_SDK_ID="$KOBALT_SDK_ID" \
            -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" -DKOBALT_COMMIT="$KOBALT_SOURCE_COMMIT" -DKOBALT_COMMIT_MODIFIED="$KOBALT_SOURCE_MODIFIED"
        cmake --build "/work/build/$target" --parallel "$JOBS"
        cmake --install /work/build/$target
        cmake -DBUILD=/work/build/$target -DSDK=/sdk -P /work/cmake/kindle/package.cmake
        if [[ $KOBALT_DEVICE_EVAL == ON ]]; then touch "/work/build/$target/package/device-eval"; fi
        mkdir -p /work/build/$target/sdk-platforms
        cp /sdk/qt/plugins/platforms/libqoffscreen.so /work/build/$target/sdk-platforms/
    '
