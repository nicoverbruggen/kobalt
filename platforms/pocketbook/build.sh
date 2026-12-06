#!/usr/bin/env bash
set -euo pipefail
if [[ $# -ne 0 ]]; then echo "Usage: bash platforms/pocketbook/build.sh" >&2; exit 2; fi
root=$(cd "$(dirname "$0")/../.." && pwd)
image=${KOBALT_POCKETBOOK_SDK_IMAGE:-$(sh "$root/platforms/sdk-image.sh" pocketbook)}
export DOCKER_CONFIG=${DOCKER_CONFIG:-"$root/build/pocketbook-sdk/docker-config"}
mkdir -p "$DOCKER_CONFIG"
jobs=${JOBS:-2}
source "$root/platforms/build-container.sh"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
load_build_config "$root"
engine=${CONTAINER_ENGINE:-docker}
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}') || {
    echo "PocketBook SDK image is unavailable locally: $image. Pull it first with: $engine pull --platform linux/amd64 $image" >&2; exit 1;
}
info=$("${CMAKE_COMMAND:-cmake}" -P "$root/platforms/source-info.cmake")
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/platforms/source-info.cmake")
export KOBALT_BUILD_NUMBER
read -r commit modified KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_RESOLVED_VERSION
cache=$("${CMAKE_COMMAND:-cmake}" -P "$root/dependencies/cache.cmake")
mkdir -p "$cache" "$root/build"
own_build_container "$root/build/pocketbook-run.XXXXXX"
export_mode=
if [[ -z "${CI:-}" && -e "$root/.git" ]]; then export_mode=export; fi
"$engine" run --cidfile "$container_run_dir/container.cid" -e "KOBALT_EXPORT_SNAPSHOT=/work/build/${container_run_dir##*/}/package" --pull=never --platform linux/amd64 --init \
    --label kobalt.purpose=pocketbook-app --user "$(id -u):$(id -g)" -e KOBALT_BUILD_NUMBER -e KOBALT_RESOLVED_VERSION -e HOME=/tmp \
    -e JOBS="$jobs" -e CMAKE_BUILD_PARALLEL_LEVEL="$jobs" -e KOBALT_CONTAINER_BUILD_ORIGIN \
    -e KOBALT_SOURCE_COMMIT="$commit" -e KOBALT_SOURCE_MODIFIED="$modified" -e KOBALT_SDK_ID="$sdk_id" \
    -v "$root:/work" -v "$cache:/dependency-cache" \
    --workdir /work/platforms/pocketbook "$image" bash -euc '
        mkdir -p /work/build/pocketbook
        exec 9>/work/build/pocketbook/application.lock
        flock -n 9 || { echo "PocketBook output is already in use" >&2; exit 1; }
        cmake --preset pocketbook -DKOBALT_DEPENDENCY_JOBS="$JOBS" \
            -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_SDK_ID="$KOBALT_SDK_ID" \
            -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" -DKOBALT_COMMIT="$KOBALT_SOURCE_COMMIT" -DKOBALT_COMMIT_MODIFIED="$KOBALT_SOURCE_MODIFIED"
        cmake --build --preset pocketbook --parallel "$JOBS"
        cmake --install /work/build/pocketbook
        cmake -DBUILD=/work/build/pocketbook -DSDK=/opt/pocketbook -P package.cmake
        if [[ $1 == export ]]; then cp /work/build/pocketbook/Kobalt-PocketBook-experimental.zip "$KOBALT_EXPORT_SNAPSHOT"; fi
    ' kobalt-pocketbook "$export_mode"
if [[ "$export_mode" == export ]]; then
    cmake -P "$root/platforms/export-package.cmake" "$root" "$container_run_dir/package" pocketbook-arm32 \
        "$KOBALT_BUILD_NUMBER" default "$commit" "$modified"
fi
