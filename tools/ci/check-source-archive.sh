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
app=${applications[0]}
# Kobo does not configure the independent update, Kindle or Android checks.
# Earlier root projects kept those tests beside the host or directly in tests/.
if [[ -f $app/CMakePresets.json ]]; then
    kindle=tests/integration/kindle
    kindle_tests=$kindle
    android=tests/integration/android
    if grep -Fq '"${host_dir}/device_test.cpp"' "$app/cmake/targets/kindle.cmake"; then
        kindle_tests=src/hosts/kindle
    fi
    if grep -Fq '/tests/android/' "$app/cmake/targets/android.cmake"; then
        android=tests/android
    fi
    migration=tests/integration/update
    if grep -Fq '"input_checks.h"' "$app/src/hosts/kindle/main.cpp"; then
        kindle=src/hosts/kindle
    fi
    if grep -Fq '/tests/kobo_profile_migration.mjs' "$app/src/hosts/kobo/update/CMakeLists.txt"; then
        migration=tests
    fi
    for member in src/hosts/kindle/launcher/{Kobalt,launch}.sh src/hosts/pocketbook/kobalt.app \
        src/hosts/kindle/{main.cpp,captures.cpp,captures.h} \
        "$kindle"/input_checks.{cpp,h} "$migration/kobo_profile_migration.mjs" \
        "$kindle_tests"/{device_test.cpp,dictionary_test.cpp,power_bridge_test.c} \
        "$kindle_tests"/qpa/{mtk_display,pointer_delivery,refresh_queue,touch_state}_test.cpp \
        "$kindle_tests"/launcher/{model,supervisor}-test.sh \
        "$android"/{AndroidLifecycle,ApkUpdate,KosyncWork,ScreenBrightness,ScreenWarmth,UserFolders}Test.java \
        tests/fixtures/{profiles/profiles.json,trevelyans-type-tester.kepub.epub} \
        src/hosts/android/app/AndroidManifest.xml.in tools/launcher/{CMakeLists.txt,CMakePresets.json}; do
        [[ -s $app/$member ]] || { echo "Missing source archive member: $member" >&2; exit 1; }
    done
fi
# The Kobo build uses the runtime fonts but not their sources or Android's Qt sources.
jq -ers '
    if length == 3 and .[0] + .[1] == .[2] then .[1]
    else error("Bundled source manifest differs from the pins") end | to_entries[] |
    if (.key | test("^[a-z0-9-]+$")) and (.value.sha256 | test("^[a-f0-9]{64}$"))
    then "\(.value.sha256)  \(.key).archive" else error("Invalid release source pin") end
' "$app/dependencies/manifest.json" "$app/dependencies/release-sources.json" "$app/upstream/manifest.json" |
    (cd "$app/upstream" && shasum -a 256 -c -)
engine=${CONTAINER_ENGINE:-docker}
image=$(sh "$root/cmake/sdk-image.sh" qt6)
"$engine" image inspect "$image" > /dev/null
"$engine" run --rm --pull=never --network none --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -e KOBALT_CONTAINER_BUILD_ORIGIN \
    --volume "$app:/work" --workdir /work "$image" bash -euc '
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
