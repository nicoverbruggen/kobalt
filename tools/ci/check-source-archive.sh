#!/bin/bash
# Configure an extracted release using only its bundled sources and prepared SDK.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
archive=${1:-$root/build/release/Kobalt-sources.tar.gz}
[[ $# -le 1 && -f $archive ]] || { echo 'Expected a Kobalt source archive' >&2; exit 2; }
source "$root/cmake/build-container.sh"
load_build_config "$root"
mkdir -p "$root/build"
scratch=$(mktemp -d "$root/build/source-archive-check.XXXXXX")
trap 'cmake -DPATHS="$scratch" -P "$root/cmake/cleanup.cmake"' EXIT
tar -xzf "$archive" -C "$scratch"
applications=("$scratch"/*/application)
[[ ${#applications[@]} == 1 && -d ${applications[0]} ]] || { echo 'Invalid source archive layout' >&2; exit 1; }
engine=${CONTAINER_ENGINE:-docker}
image=$(sh "$root/cmake/sdk-image.sh" qt6)
"$engine" image inspect "$image" > /dev/null
"$engine" run --rm --pull=never --network none --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -e KOBALT_CONTAINER_BUILD_ORIGIN \
    --volume "${applications[0]}:/work" --workdir /work "$image" bash -euc '
        [[ ! -e /work/.git && -f /work/source-info.json ]]
        [[ -f /work/src/engine/blaze/crengine/include/lvdocview.h ]]
        [[ ! -e /work/dependencies/crengine-patches.txt && ! -e /work/upstream/crengine.archive ]]
        info_script=/work/cmake/source-info.cmake
        if [[ ! -f "$info_script" ]]; then info_script=/work/platforms/source-info.cmake; fi
        info=$(cmake -P "$info_script")
        read -r commit modified version <<< "$info"
        number=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$info_script")
        if [[ ! -f /work/CMakePresets.json && -f /work/platforms/kobo/CMakePresets.json ]]; then
            cd /work/platforms/kobo
        fi
        cmake --preset qt6 -DKOBALT_BUILD_TESTS=ON -DKOBALT_BUILD_NUMBER="$number" -DKOBALT_COMMIT="$commit" -DKOBALT_COMMIT_MODIFIED="$modified"
        grep -F "$commit" /work/build/kobo-qt6/build_info.h
        grep -F "$version" /work/build/kobo-qt6/assets/runtime/manifest.json > /dev/null
        mv /work/upstream/harfbuzz.archive /work/upstream/harfbuzz.saved
        if cmake --preset qt6 > /work/missing-source.log 2>&1; then
            echo "Accepted a missing bundled archive" >&2; exit 1
        fi
        grep -F "Missing bundled source archive: harfbuzz" /work/missing-source.log
        cp /work/upstream/harfbuzz.saved /work/upstream/harfbuzz.archive
        printf damage >> /work/upstream/harfbuzz.archive
        if cmake --preset qt6 > /work/changed-source.log 2>&1; then
            echo "Accepted a changed bundled archive" >&2; exit 1
        fi
        grep -F "Bundled source checksum mismatch: harfbuzz" /work/changed-source.log
    '
echo 'PASS: Git-free release source configuration with networking disabled'
