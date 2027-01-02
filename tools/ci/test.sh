#!/bin/bash
# Local release checks. Never modify the application's Git state.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
for script in tools/ci/*.sh platforms/prepare-dependencies.sh cmake/prepare-dependencies.sh cmake/android/*.sh cmake/kobo/*.sh cmake/kindle/*.sh cmake/pocketbook/*.sh cmake/sdk-image.sh cmake/build-container.sh cmake/kobuild.sh; do bash -n "$script"; done
mkdir -p build
scratch=$(mktemp -d "$root/build/release-check.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
bash tools/git/test.sh
# The compiler is a policy choice, independent of the installed SDK and runner.
(
    source cmake/kobuild.sh
    unset CONTAINER_ENGINE KOBALT_BUILD_BACKEND KOBALT_UPDATE_TEST_SERVER KOBALT_ANDROID_IMAGE KOBUILD_HOME KOBALT_FONT_TABLE
    root=$scratch/setup
    mkdir -p "$root/build/kobuild"
    use_kobuild kobo
    KOBALT_BUILD_BACKEND=native use_kobuild kobo
    # An SDK is ready only if both its version and its commit match the pins.
    mkdir -p "$root/cmake" "$root/build/reader-sdk/current/host" "$root/build/kobuild/font-metadata"
    echo 'set(commit abc123)' > "$root/cmake/install-kobuild.cmake"
    echo fonts > "$root/build/kobuild/font-metadata/bundled_font_data.inc"
    touch "$root/build/reader-sdk/kobuild"
    echo 1.0.0-rc.2 > "$root/build/reader-sdk/current/version"
    echo "$(uname -s)-$(uname -m)" > "$root/build/reader-sdk/current/host/platform"
    if kobuild_ready; then exit 1; fi
    for commit in def456 abc123-modified; do
        echo "$commit" > "$root/build/reader-sdk/current/commit"
        if kobuild_ready; then exit 1; fi
    done
    echo abc123 > "$root/build/reader-sdk/current/commit"
    kobuild_ready
    for version in 1.0.0 1.0.0-rc; do
        echo "$version" > "$root/build/reader-sdk/current/version"
        if kobuild_ready; then exit 1; fi
    done
    echo 1.0.0-rc.2 > "$root/build/reader-sdk/current/version"
    echo 'set(commit PENDING)' > "$root/cmake/install-kobuild.cmake"
    if kobuild_ready; then exit 1; fi
    for family in kobo android kindle pocketbook; do
        CONTAINER_ENGINE=podman use_kobuild "$family"
        if KOBALT_BUILD_BACKEND=container use_kobuild "$family"; then exit 1; fi
    done
    KOBALT_UPDATE_TEST_SERVER=ON use_kobuild kobo
    CI=true use_kobuild kobo
    if KOBALT_ANDROID_IMAGE=test use_kobuild android; then exit 1; fi
    # Reject an altered host archive before unpacking or installing it.
    cp cmake/install-kobuild.cmake "$root/cmake/"
    echo bad > "$scratch/invalid.tar"
    if KOBUILD_HOME="$scratch/uninstalled" KOBUILD_ARCHIVE="$scratch/invalid.tar" \
        cmake -P "$root/cmake/install-kobuild.cmake" > "$scratch/error" 2>&1; then exit 1; fi
    grep -Eq 'SHA-256 mismatch|No kobuild .* SDK for' "$scratch/error"
    [[ ! -e $scratch/uninstalled ]]

    # A matching archive stamp must not hide a stale version or commit.
    installer="$root/cmake/install-kobuild.cmake"
    if id=$(cmake -DPRINT_KOBUILD_ID=ON -P "$installer" 2>/dev/null); then
        export KOBUILD_HOME="$root/build/reader-sdk"
        unset KOBUILD_ARCHIVE
        sdk="$KOBUILD_HOME/current"
        touch "$KOBUILD_HOME/install.cmake"
        printf '%s %s' "${id##*:}" "$(cd "$sdk" && pwd -P)" > "$KOBUILD_HOME/kobalt-sdk.sha256"
        for field in version commit; do
            sed -n "s/^set($field \\(.*\\))$/\\1/p" "$installer" > "$sdk/$field"
        done
        cmake -P "$installer" > "$scratch/installed"
        grep -q 'Using installed kobuild' "$scratch/installed"
        for field in version commit; do
            mv "$sdk/$field" "$sdk/original"
            echo stale > "$sdk/$field"
            if cmake -P "$installer" > "$scratch/error" 2>&1; then exit 1; fi
            grep -q "Unexpected kobuild $field" "$scratch/error"
            mv "$sdk/original" "$sdk/$field"
        done
    fi
)
# The workspace calls the setup entry point from outside the checkout.
mkdir -p "$scratch/setup/platforms" "$scratch/setup/cmake"
cp platforms/prepare-dependencies.sh "$scratch/setup/platforms/"
printf 'echo "$1"\n' > "$scratch/setup/cmake/prepare-dependencies.sh"
[[ $(bash "$scratch/setup/platforms/prepare-dependencies.sh" fixture) == fixture ]]
cmake "-DTEST_TMP_ROOT=$scratch" -P tests/build/strings-test.cmake
cmake "-DTEST_TMP_ROOT=$scratch" -P tools/checks/source-checks-test.cmake
cmake "-DTEST_TMP_ROOT=$scratch" -P tests/build/validation-areas.cmake
cmake "-DTEST_TMP_ROOT=$scratch" -P tests/build/test-validation-record.cmake
cat > "$scratch/version.cmake" <<'CMAKE'
include("$ENV{KOBALT_TEST_ROOT}/cmake/release-version.cmake")
kobalt_release_version(actual "$ENV{KOBALT_TEST_ROOT}")
if(NOT actual STREQUAL "$ENV{KOBALT_TEST_EXPECTED}")
    message(FATAL_ERROR "Unexpected version: ${actual}")
endif()
CMAKE
export KOBALT_TEST_ROOT=$root
for version in v1.0-beta.4 v1.0 v1.2.3; do
    KOBALT_RESOLVED_VERSION=$version KOBALT_TEST_EXPECTED=$version cmake -P "$scratch/version.cmake"
done
for version in '../bad' '1.0' 'v1.0;bad' 'v1.0/evil'; do
    if KOBALT_RESOLVED_VERSION=$version cmake -P "$scratch/version.cmake" > "$scratch/error" 2>&1; then echo 'Accepted invalid version' >&2; exit 1; fi
done
# Build provenance selects logging, even when branch versions contain beta.
for ref in refs/heads/main refs/heads/develop refs/heads/nightly; do
    [[ $(GITHUB_REF=$ref bash tools/ci/diagnostics.sh v1.0-beta.6) == ON ]]
done
for version in v1.0 v1.0-beta.6 v1.0-RC.1; do
    [[ $(GITHUB_REF=refs/tags/$version bash tools/ci/diagnostics.sh "$version") == OFF ]]
done
for version in v1.0-nightly v1.0-nightly.12 v1.0-interim.3; do
    [[ $(GITHUB_REF=refs/tags/$version bash tools/ci/diagnostics.sh "$version") == ON ]]
done
# Exercise the real CI wrapper with fixture SDK/package builders.
export KOBALT_BUILD_BACKEND=container
mkdir -p "$scratch/ci/tools/ci" "$scratch/ci/cmake/kobo" "$scratch/ci-bin"
cp tools/ci/{build,diagnostics}.sh "$scratch/ci/tools/ci/"
cp cmake/{source-info.cmake,kobuild.sh,host-fonts.cmake} "$scratch/ci/cmake/"
echo '{"buildNumber":42001}' > "$scratch/ci/source-info.json"
printf '#!/bin/bash\nprintf "%%s\\n" "$KOBALT_RELEASE_VERSION"\n' > "$scratch/ci/tools/ci/version.sh"
printf '#!/bin/bash\necho "fixture-$1"\n' > "$scratch/ci/cmake/sdk-image.sh"
printf '#!/bin/bash\nexit 0\n' > "$scratch/ci-bin/docker"
chmod +x "$scratch/ci-bin/docker"
cat > "$scratch/ci/cmake/kobo/build.sh" <<'SH'
#!/bin/bash
set -eu
directory=build/kobo-$1
[[ $KOBALT_BUILD_BACKEND == container ]]
mkdir -p "$directory"
suffix=
[[ $KOBALT_VERBOSE_DIAGNOSTICS != ON ]] || suffix=-diagnostic
printf '%s' "$KOBALT_VERBOSE_DIAGNOSTICS" > "$directory/Kobalt-nickel-$1$suffix.zip"
printf '%s' "$JOBS" > "$directory/jobs"
printf '%s' "$KOBALT_DOCKER_CPUS" > "$directory/cpus"
SH
for target in qt5 qt6; do
    for channel in release interim; do
        if [[ $channel == release ]]; then ref=refs/tags/v1.0-beta.6; expected=OFF
        else ref=refs/heads/develop; expected=ON; fi
        KOBALT_BUILD_BACKEND=container KOBALT_DOCKER_CPUS=2 JOBS=3 GITHUB_REF=$ref KOBALT_RELEASE_VERSION=v1.0-beta.6 PATH="$scratch/ci-bin:$PATH" \
            bash "$scratch/ci/tools/ci/build.sh" "$target"
        [[ $(cat "$scratch/ci/build/release/Kobalt-$target.zip") == "$expected" ]]
        jq -e '.buildNumber == 42001' "$scratch/ci/build/release/build-$target.json" >/dev/null
        [[ $(cat "$scratch/ci/build/kobo-$target/jobs") == 3 ]]
        [[ $(cat "$scratch/ci/build/kobo-$target/cpus") == 2 ]]
    done
done
for target in kindle pocketbook; do
    mkdir -p "$scratch/ci/cmake/$target"
    if [[ $target == kindle ]]; then name=Kobalt-kindle-universal.zip
    else name=Kobalt-pocketbook-universal.zip; fi
    cat > "$scratch/ci/cmake/$target/build.sh" <<'SH'
set -eu
if [[ $target == pocketbook ]]; then
    [[ $KOBALT_POCKETBOOK_SDK_IMAGE == fixture-pocketbook ]]
    [[ $KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE == fixture-pocketbook-armhf ]]
fi
mkdir -p "build/$target"
(cd "build/$target" && printf '%s' "$target" > "$name" && shasum -a 256 "$name" > "$name.sha256")
SH
    target="$target" name="$name" KOBALT_RELEASE_VERSION=v1.0-beta.6 PATH="$scratch/ci-bin:$PATH" \
        bash "$scratch/ci/tools/ci/build.sh" "$target"
    [[ $(cat "$scratch/ci/build/release/$name") == "$target" ]]
    jq -e --arg target "$target" '.target == $target and .buildNumber == 42001 and (.sha256 | length == 64)' \
        "$scratch/ci/build/release/build-$target.json" >/dev/null
done
jq -e '.armhfSdk == "fixture-pocketbook-armhf" and .sdk == "fixture-pocketbook"' "$scratch/ci/build/release/build-pocketbook.json" >/dev/null
(cd "$scratch/ci/build/release" && shasum -a 256 -c Kobalt-kindle-universal.zip.sha256)
# RC2's temporary diagnostic name is for reading the release, never writing.
ln -s Kobalt-nickel-qt5.zip "$scratch/Kobalt-nickel-qt5-diagnostic.zip"
if (cd "$scratch" && KOBALT_NATIVE_KOBO_DIAGNOSTICS=OFF cmake -DOUTPUT="$scratch/Kobalt-nickel-qt5-diagnostic.zip" \
    -P "$root/cmake/kobo/package.cmake") > "$scratch/alias.log" 2>&1; then
    echo 'Accepted a diagnostic write through the release alias' >&2; exit 1
fi
grep -q 'Cannot write a native release through a ZIP alias' "$scratch/alias.log"
# The ABI jobs transfer the install tree and compiled build identity. Exercise
# both sides through the public wrapper, including a stale runtime rejection.
(
    cd "$scratch/ci"
    export PATH="$scratch/ci-bin:$PATH" KOBALT_RELEASE_VERSION=v1.0-beta.6
    cat > cmake/kindle/build-runtime.sh <<'SH'
set -eu
runtime=${KOBALT_KINDLE_TARGET:-$1}
mkdir -p "build/$runtime/package/bin"
printf 'kobaltCommit = "%s"\nkobaltBuildNumber = "%s"\n' "$(git rev-parse --short HEAD)" "${FIXTURE_NUMBER:-42001}" > "build/$runtime/build_info.h"
touch "build/$runtime/package/bin/test"
chmod +x "build/$runtime/package/bin/test"
SH
    cp cmake/kindle/build-runtime.sh cmake/pocketbook/build.sh
    cat > cmake/kindle/archive.cmake <<'CMAKE'
if(NOT EXISTS "${BUILD}/package/bin/test" OR NOT EXISTS "${BUILD}-softfp/package/bin/test")
    message(FATAL_ERROR "Missing Kindle ABI")
endif()
set(file Kobalt-kindle-universal.zip)
file(WRITE "${BUILD}/${file}" "assembled")
file(SHA256 "${BUILD}/${file}" hash)
file(WRITE "${BUILD}/${file}.sha256" "${hash}  ${file}\n")
CMAKE
    cat > cmake/pocketbook/universal.cmake <<'CMAKE'
if(NOT EXISTS "${SOFTFP}/bin/test" OR NOT EXISTS "${ARMHF}/bin/test")
    message(FATAL_ERROR "Missing PocketBook ABI")
endif()
file(WRITE "${OUTPUT}" "assembled")
CMAKE
    for abi in kindle kindle-softfp pocketbook pocketbook-armhf; do
        bash tools/ci/build.sh "$abi" --runtime
        mv "build/$abi" "build/original-$abi"
    done
    for device in kindle pocketbook; do
        bash tools/ci/build.sh "$device" --assemble
        [[ $(cat "build/release/Kobalt-$device-universal.zip") == assembled ]]
    done
    [[ -x build/kindle-softfp/package/bin/test && -x build/pocketbook-armhf/package/bin/test ]]
    FIXTURE_NUMBER=42000 bash tools/ci/build.sh kindle-softfp --runtime
    if bash tools/ci/build.sh kindle --assemble; then echo 'Accepted a stale ABI' >&2; exit 1; fi

    # Exercise the native CI matrix without downloading the real host archive.
    export KOBALT_BUILD_BACKEND=native KOBALT_FONT_TABLE="$PWD/table" KOBUILD_HOME="$PWD/sdk"
    mkdir -p sdk
    echo fonts > table
    cp "$scratch/ci-bin/docker" "$scratch/ci-bin/qemu-arm"
    echo 'load_build_config() { export FIXTURE_OTA="$*"; }' > cmake/build-container.sh
    echo 'execute_process(COMMAND "${CMAKE_COMMAND}" -E echo registered)' > cmake/load-lock.cmake
    echo 'execute_process(COMMAND "${CMAKE_COMMAND}" -E echo native-sdk)' > cmake/install-kobuild.cmake
    cat > sdk/kobuild <<'SH'
set -eu
if [[ $1 == prepare ]]; then
    mkdir -p "$KOBUILD_BUILD_ROOT/font-metadata"
    echo prepared > "$KOBUILD_BUILD_ROOT/font-metadata/bundled_font_data.inc"
    exit 0
fi
[[ -s $KOBALT_FONT_TABLE ]]
if [[ $2 == qt* ]]; then
    [[ $FIXTURE_OTA == "$PWD KOBALT_UPDATE_API_URL ON" ]]
    [[ $CMAKE_C_COMPILER_LAUNCHER == "$PWD/build/ci-bin/ccache" && $CMAKE_CXX_COMPILER_LAUNCHER == "$CMAKE_C_COMPILER_LAUNCHER" ]]
    mode=$KOBALT_NATIVE_KOBO_DIAGNOSTICS
    if [[ $1 == test ]]; then
        [[ ${FAIL_ADAPTER:-0} == 0 ]] || exit 17
        mkdir -p "$KOBUILD_BUILD_ROOT/tests/$2"
        echo "$mode" > "$KOBUILD_BUILD_ROOT/tests/$2/tested"
    else
        cd "$KOBUILD_BUILD_ROOT/$2"
        [[ $1 == build && $(cat tested) == "$mode" ]]
        rm tested
        diagnostic="Kobalt-nickel-$2-diagnostic.zip"
        archive=$diagnostic
        if [[ $mode == OFF ]]; then
            archive="Kobalt-nickel-$2.zip"
            [[ $(readlink "$diagnostic") == "$archive" ]]
        fi
        if [[ ${WRONG_OUTPUT:-0} == 1 ]]; then
            rm "$diagnostic"
            echo wrong > "$diagnostic"
            exit 0
        fi
        echo "$2 $mode" > "$archive"
        # Both RC2 package inspectors open this name, even for releases.
        [[ $(cat "$diagnostic") == "$2 $mode" ]]
        [[ ${FAIL_INSPECTION:-0} == 0 ]] || exit 18
    fi
    exit 0
fi
[[ $1 == build ]]
mkdir -p "$KOBUILD_BUILD_ROOT/$2/package/bin"
printf 'kobaltCommit = "%s"\nkobaltBuildNumber = "42001"\n' "$(git rev-parse --short HEAD)" > "$KOBUILD_BUILD_ROOT/$2/build_info.h"
touch "$KOBUILD_BUILD_ROOT/$2/package/bin/test"
SH
    for abi in kindle kindle-softfp pocketbook pocketbook-armhf; do
        bash tools/ci/build.sh "$abi" --runtime
        mv "build/kobuild/$abi" "build/native-$abi"
    done
    for device in kindle pocketbook; do
        bash tools/ci/build.sh "$device" --assemble
        jq -e '.sdk == "native-sdk"' "build/release/build-$device.json" >/dev/null
    done
    if KOBALT_BUILD_BACKEND=container bash tools/ci/build.sh kindle --assemble; then
        echo 'Accepted a runtime from a different SDK' >&2; exit 1
    fi
    export KOBALT_PLATFORM_CCACHE=1
    for target in qt5 qt6; do
        for ref in heads/develop heads/main tags/v1.0-nightly.1 tags/v1.0-interim.2 tags/v1.0-beta.6 tags/v1.0-RC.1 tags/v1.0; do
            version=${ref#tags/}
            case $ref in
                heads/*) expected=ON; version=v1.0-beta.6 ;;
                *-nightly.*|*-interim.*) expected=ON ;;
                *) expected=OFF ;;
            esac
            GITHUB_REF=refs/$ref KOBALT_RELEASE_VERSION=$version bash tools/ci/build.sh "$target"
            zip="build/release/Kobalt-$target.zip"
            [[ $(cat "$zip") == "$target $expected" ]]
            jq -e --arg sha "$(shasum -a 256 "$zip" | awk '{print $1}')" --arg target "$target" --arg version "$version" \
                '.sdk == "native-sdk" and .target == $target and .version == $version and .buildNumber == 42001 and .sha256 == $sha' \
                "build/release/build-$target.json" >/dev/null
        done
        release="build/kobuild/release/tests/$target"
        [[ ! -L $release/Kobalt-nickel-$target-diagnostic.zip ]]
        # The previous successful release left a valid ZIP in the same tree.
        if WRONG_OUTPUT=1 GITHUB_REF=refs/tags/v1.0-beta.6 bash tools/ci/build.sh "$target"; then
            echo 'Accepted a stale release ZIP after a diagnostic-only build' >&2; exit 1
        fi
        if FAIL_INSPECTION=1 GITHUB_REF=refs/tags/v1.0-beta.6 bash tools/ci/build.sh "$target"; then
            echo 'A failed SDK inspection did not block packaging' >&2; exit 1
        else
            [[ $? == 18 ]]
        fi
        [[ ! -L $release/Kobalt-nickel-$target-diagnostic.zip ]]
    done
    # A direct build without a table uses the native generator. Workflow
    # consumers must stage the checked-in table and verify its digest.
    env -u KOBALT_FONT_TABLE GITHUB_REF=refs/heads/develop bash tools/ci/build.sh qt5
    [[ $(<build/kobuild/font-metadata/bundled_font_data.inc) == prepared ]]
    mkdir -p assets/fonts build/font-metadata
    table=build/font-metadata/bundled_font_data.inc
    for value in missing '' changed fonts; do
        printf stale > "$table"
        if [[ $value != missing ]]; then
            printf '%s' "$value" > assets/fonts/bundled_font_data.inc
        fi
        if env -u KOBALT_FONT_TABLE KOBALT_CI_FONT_SHA256="$(printf fonts | shasum -a 256 | awk '{print $1}')" \
            GITHUB_REF=refs/heads/develop bash tools/ci/build.sh qt5; then
            [[ $value == fonts ]]
            cmp assets/fonts/bundled_font_data.inc "$table"
        else
            [[ $value != fonts ]]
        fi
    done
    if FAIL_ADAPTER=1 GITHUB_REF=refs/heads/develop bash tools/ci/build.sh qt5; then
        echo 'A failed adapter test did not block packaging' >&2; exit 1
    fi
    if FAIL_ADAPTER=1 GITHUB_REF=refs/tags/v1.0-beta.6 bash tools/ci/build.sh qt6; then
        echo 'A failed release adapter test did not block packaging' >&2; exit 1
    fi
)
env -u JOBS -u KOBALT_DOCKER_CPUS GITHUB_REF=refs/heads/develop KOBALT_RELEASE_VERSION=v1.0-beta.6 PATH="$scratch/ci-bin:$PATH" \
    bash "$scratch/ci/tools/ci/build.sh" qt6
[[ $(cat "$scratch/ci/build/kobo-qt6/jobs") == "$(getconf _NPROCESSORS_ONLN)" ]]
[[ $(cat "$scratch/ci/build/kobo-qt6/cpus") == "$(getconf _NPROCESSORS_ONLN)" ]]
if JOBS=invalid PATH="$scratch/ci-bin:$PATH" bash "$scratch/ci/tools/ci/build.sh" qt6 > "$scratch/error" 2>&1; then
    echo 'CI accepted invalid compiler parallelism' >&2; exit 1
fi
# Run the native wrapper with fake tools, including its container command.
# Tags cannot request reduced coverage; branches keep the everyday mode.
mkdir -p "$scratch/native/tools/ci" "$scratch/native/cmake" "$scratch/native/dependencies" "$scratch/native-bin"
cp tools/ci/native-tests.sh "$scratch/native/tools/ci/"
cp dependencies/cache.cmake "$scratch/native/dependencies/"
cp cmake/{sdk-image.sh,build-container.sh} "$scratch/native/cmake/"
cat > "$scratch/native-bin/cmake" <<'SH'
#!/bin/bash
if [[ $1 == -DOTA_VARIABLE=* ]]; then
    echo other
elif [[ $1 == -P ]]; then
    printf '%s/cache\n' "$KOBALT_NATIVE_FIXTURE"
else
    if [[ $1 == --preset ]]; then
        printf '%s\n' "$2" > "$KOBALT_NATIVE_FIXTURE/configure-preset"
        printf '%s\n' "$@" > "$KOBALT_NATIVE_FIXTURE/configure-args"
    elif [[ $1 == --build && $2 == --preset ]]; then
        printf '%s\n' "$3" > "$KOBALT_NATIVE_FIXTURE/build-preset"
    fi
    for argument in "$@"; do
        if [[ $argument == -DKOBALT_SDK_ID=* ]]; then
            printf '%s' "${argument#*=}" > "$KOBALT_NATIVE_FIXTURE/sdk-id"
        fi
    done
fi
SH
cat > "$scratch/native-bin/ctest" <<'SH'
#!/bin/bash
printf '%s\n' "$KOBALT_TEST_ALL_VARIANTS" > "$KOBALT_NATIVE_FIXTURE/variants"
if [[ -n ${KOBALT_TEST_EXPORT_ARCHIVE:-} ]]; then
    [[ $KOBALT_TEST_EXPORT_ARCHIVE == "$PWD/build/annotations.zip" ]] || exit 1
    printf '%s\n' "$*" > "$KOBALT_NATIVE_FIXTURE/export-args"
else
    printf '%s\n' "$*" > "$KOBALT_NATIVE_FIXTURE/ctest-args"
fi
exit "${KOBALT_NATIVE_FAILURE:-0}"
SH
cat > "$scratch/native-bin/docker" <<'SH'
#!/bin/bash
set -eu
[[ $1 != pull ]] || exit 0
if [[ $1 == image && $2 == inspect ]]; then printf 'fixture-sdk\n'; exit 0; fi
[[ $1 == run ]]
shift
printf '%s\n' "$@" > "$KOBALT_NATIVE_FIXTURE/container-args"
environment=()
while [[ $1 != bash ]]; do
    if [[ $1 == -e ]]; then environment+=("$2"); shift; fi
    shift
done
env "${environment[@]}" "$@"
SH
chmod +x "$scratch/native-bin/"*
export KOBALT_NATIVE_FIXTURE="$scratch/native"
export KOBALT_NATIVE_LINKER=default
for ref in refs/heads/develop refs/heads/main refs/tags/v1.0-beta.6 refs/tags/v1.0; do
    [[ $ref != refs/tags/* ]] && expected=0 || expected=1
    GITHUB_REF=$ref KOBALT_TEST_ALL_VARIANTS=$((1 - expected)) JOBS=2 \
        CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
        PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh"
    [[ $(cat "$scratch/native/variants") == "$expected" ]]
    [[ $(cat "$scratch/native/sdk-id") == fixture-sdk ]]
    grep -Fxq -- '-DCMAKE_EXE_LINKER_FLAGS=' "$scratch/native/configure-args"
done
if GITHUB_REF=refs/tags/v1.0 KOBALT_NATIVE_FAILURE=7 JOBS=2 \
    CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
    PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh"; then
    echo 'Native CI ignored a failed test suite' >&2; exit 1
fi
GITHUB_REF=refs/heads/develop JOBS=2 KOBALT_TEST_SHARD=2 KOBALT_TEST_SHARDS=3 \
    CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
    PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh" test
[[ $(cat "$scratch/native/ctest-args") == '--preset linux --parallel 2 -I 2,,3' ]]
# CTest must start expensive tests first even when their indices come last.
(
    cd "$scratch/native"
    mkdir -p build/desktop-linux
    for i in {1..9}; do
        echo "add_test(case$i cmake -E true)" >> build/desktop-linux/CTestTestfile.cmake
        echo "case$i 1 $i" >> "build/costs-$((1 + i % 3)).txt"
    done
    ctest --test-dir build/desktop-linux --show-only=json-v1 > build/native-inventory.json
    GITHUB_OUTPUT="$PWD/matrix" KOBALT_TEST_SHARDS=3 node "$root/tools/ci/native-shards.cjs"
    grep -Fxq 'shards=[1,2,3]' matrix
)
run_planned_shard() {
    KOBALT_USE_SHARD_PLAN=1 KOBALT_TEST_SHARD=3 KOBALT_TEST_SHARDS=3 JOBS=2 \
        CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
        PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh" test
}
run_planned_shard
[[ $(cat "$scratch/native/ctest-args") == '--preset linux --parallel 2 -I 0,0,1,1,6,7' ]]
ctest --test-dir "$scratch/native/build/desktop-linux" --parallel 2 -I 0,0,1,1,6,7 > "$scratch/shard.log"
[[ $(awk '/Start +[0-9]+:/ {print $NF}' "$scratch/shard.log") == $'case7\ncase6\ncase1' ]]
: > "$scratch/native/build/desktop-linux/shard-3"
if run_planned_shard; then echo 'Accepted an empty shard plan' >&2; exit 1; fi
rm "$scratch/native/ctest-args"
GITHUB_REF=refs/heads/develop JOBS=2 KOBALT_NATIVE_LINKER=lld \
    CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
    PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh" build
[[ $(cat "$scratch/native/ctest-args") == '--preset linux --show-only=json-v1' ]]
[[ $(cat "$scratch/native/export-args") == '--preset linux -R ^model[.]highlight-store$ --no-tests=error' ]]
[[ $(cat "$scratch/native/configure-preset") == linux ]]
[[ $(cat "$scratch/native/build-preset") == linux-tests ]]
grep -Fxq -- '-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -Wl,--strip-debug' "$scratch/native/configure-args"
grep -Fxq 'CCACHE_MAXSIZE=1500M' "$scratch/native/container-args"
KOBALT_NATIVE_SANITIZE=1 JOBS=2 \
    CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
    PATH="$scratch/native-bin:$PATH" bash "$scratch/native/tools/ci/native-tests.sh"
[[ $(cat "$scratch/native/configure-preset") == linux-sanitize ]]
[[ $(cat "$scratch/native/build-preset") == linux-sanitize ]]
grep -Fxq -- '-DCMAKE_EXE_LINKER_FLAGS=' "$scratch/native/configure-args"
[[ $(cat "$scratch/native/ctest-args") == '--preset linux-sanitize' ]]
# The linked checkout's .git file must resolve inside the Linux container.
git -C "$scratch/native" init -q
git -C "$scratch/native" add cmake tools dependencies
git -C "$scratch/native" -c user.name=Test -c user.email=test@localhost -c commit.gpgsign=false \
    -c core.hooksPath=/dev/null commit -qm fixture
git -C "$scratch/native" -c core.hooksPath=/dev/null worktree add --quiet --detach "$scratch/linked native"
for checkout in "$scratch/native" "$scratch/linked native"; do
    CONTAINER_ENGINE="$scratch/native-bin/docker" CMAKE_COMMAND="$scratch/native-bin/cmake" \
        PATH="$scratch/native-bin:$PATH" bash "$checkout/tools/ci/native-tests.sh" test
    if [[ $checkout == "$scratch/native" ]]; then
        grep -Fxq "$checkout:/work" "$scratch/native/container-args"
    else
        grep -Fxq "$checkout:$checkout" "$scratch/native/container-args"
        grep -Fxq "$scratch/native/.git:$scratch/native/.git:ro" "$scratch/native/container-args"
        grep -Fxq "$checkout" "$scratch/native/container-args"
    fi
done
if KOBALT_TEST_SHARD=3 KOBALT_TEST_SHARDS=2 bash tools/ci/native-tests.sh test; then
    echo 'Native CI accepted an invalid shard' >&2; exit 1
fi
echo 'PASS: native CI coverage selection, sharding, sanitizer opt-in and failure propagation'
# Source manifests must have disjoint names and complete checksums.
jq -es '([.[0]|keys[]] + [.[1]|keys[]]) as $keys | ($keys|length)==($keys|unique|length) and (all(.[]|to_entries[]; (.key|test("^[a-z0-9-]+$")) and (.value.url|startswith("https://")) and (.value.sha256|test("^[a-f0-9]{64}$"))))' dependencies/manifest.json dependencies/release-sources.json > /dev/null
# Fail closed before consulting tools or producing an APK when secrets are absent.
if env -u KOBALT_ANDROID_KEYSTORE bash cmake/android/sign-apk.sh missing.apk "$scratch/output.apk" > "$scratch/error" 2>&1; then echo 'Signing accepted a missing key' >&2; exit 1; fi
[[ ! -e "$scratch/output.apk" ]]
# The debug launcher must also work with macOS's Bash 3 and no signing mounts.
unset QT_ANDROID_ARMV7_PATH
export GITHUB_ACTIONS=true GITHUB_REPOSITORY=nicoverbruggen/kobalt
cat > "$scratch/container-engine" <<'SH'
#!/bin/bash
if [[ $1 == image && $2 == inspect ]]; then
    printf 'arm64 fixture-sdk\n'
elif [[ $1 != run ]]; then
    exit 1
elif [[ -n ${KOBALT_TEST_ENGINE_LOG:-} ]]; then
    printf '%s\n' "$KOBALT_RESOLVED_VERSION" "$*" \
        "${KOBALT_UPDATE_API_URL:-}" "${KOBALT_ANDROID_UPDATE_API_URL:-}" >> "$KOBALT_TEST_ENGINE_LOG"
fi
SH
chmod +x "$scratch/container-engine"
CI=1 CONTAINER_ENGINE="$scratch/container-engine" KOBALT_ANDROID_IMAGE=fixture-sdk KOBALT_ANDROID_RELEASE=0 \
    bash cmake/android/build.sh
# A Git-free source export must not inherit its enclosing checkout's identity.
exported="$scratch/export/application"
mkdir -p "$exported/cmake/android" "$exported/cmake/kobo" "$exported/assets" "$exported/dependencies"
cp dependencies/cache.cmake "$exported/dependencies/"
cp cmake/{source-info.cmake,release-version.cmake,sdk-image.sh,build-config.cmake,build-container.sh,kobuild.sh,export-package.cmake,load-lock.cmake,validation-record.cmake} "$exported/cmake/"
cp cmake/android/build.sh "$exported/cmake/android/"
cp cmake/kobo/build.sh "$exported/cmake/kobo/"
printf '{"targetVersion":"1.0"}\n' > "$exported/assets/manifest.json"
printf '{"commit":"ffffffffffffffffffffffffffffffffffffffff","version":"v9.8.7-beta.6","buildNumber":42001}\n' > "$exported/source-info.json"
[[ $(env -u KOBALT_RELEASE_VERSION cmake -P "$exported/cmake/source-info.cmake") == 'fffffff OFF v9.8.7-beta.6' ]]
[[ $(KOBALT_RELEASE_VERSION=v9.8.8 cmake -P "$exported/cmake/source-info.cmake") == 'fffffff OFF v9.8.7-beta.6' ]]
env -u KOBALT_RELEASE_VERSION CONTAINER_ENGINE="$scratch/container-engine" \
    KOBALT_TEST_ENGINE_LOG="$scratch/export-engine.log" bash "$exported/cmake/android/build.sh"
env -u KOBALT_RELEASE_VERSION KOBALT_UPDATE_API_URL=https://kobo.example.org/ota CONTAINER_ENGINE="$scratch/container-engine" \
    KOBALT_TEST_ENGINE_LOG="$scratch/export-engine.log" bash "$exported/cmake/kobo/build.sh" qt6
grep -Fx 'https://kobo.example.org/ota' "$scratch/export-engine.log" > /dev/null
# A Git-free export uses its own dependency cache, created on the host and
# mounted at the fixed container path.
[[ -d $exported/build/dependency-cache ]]
[[ $(grep -cF -- "--volume $exported/build/dependency-cache:/dependency-cache" "$scratch/export-engine.log") == 2 ]]
[[ $(grep -cF -- "--target kobalt-font-metadata" "$scratch/export-engine.log") == 2 ]]
[[ $(grep -cF -- "-DKOBALT_DEPENDENCY_CACHE=/dependency-cache" "$scratch/export-engine.log") == 4 ]]
grep -Fx 'v9.8.7-beta.6' "$scratch/export-engine.log" > /dev/null
grep -F 'fffffff OFF' "$scratch/export-engine.log" > /dev/null

# The verified workflow table must also reach the Android container.
table="$exported/build/font-metadata/bundled_font_data.inc"
mkdir -p "$(dirname "$table")"
echo fonts > "$table"
env -u KOBALT_RELEASE_VERSION KOBALT_FONT_TABLE="$table" KOBALT_CI_FONT_SHA256="$(shasum -a 256 "$table" | awk '{print $1}')" \
    CONTAINER_ENGINE="$scratch/container-engine" KOBALT_TEST_ENGINE_LOG="$scratch/restored.log" bash "$exported/cmake/android/build.sh"
grep -Fq 'cmake --preset android' "$scratch/restored.log"
if grep -Fq -- '--target kobalt-font-metadata' "$scratch/restored.log"; then exit 1; fi

# The launcher must use the native test compiler for both diagnostic modes,
# even with a container engine configured. Only the runner may call it.
(
    cd "$exported"
    unset KOBALT_BUILD_BACKEND
    export KOBUILD_HOME="$PWD/sdk" KOBALT_FONT_TABLE="$table" CONTAINER_ENGINE=false
    mkdir -p sdk/current/host
    echo 'set(commit abc123)' > cmake/install-kobuild.cmake
    echo abc123 > sdk/current/commit
    echo 1.0.0-rc.2 > sdk/current/version
    echo "$(uname -s)-$(uname -m)" > sdk/current/host/platform
    cat > sdk/kobuild <<'SH'
set -eu
[[ $1 == test && $2 == "$TARGET" && $KOBALT_NATIVE_KOBO_DIAGNOSTICS == "$MODE" ]]
[[ $KOBALT_NATIVE_UPDATE_TEST_SERVER == ON && $KOBUILD_BUILD_ROOT == "$OUTPUT" ]]
exit "${EXIT_STATUS:-0}"
SH
    for target in qt5 qt6; do
        for mode in OFF ON; do
            output="$PWD/build/kobuild"
            if [[ $mode == OFF ]]; then output+=/release; fi
            TARGET=$target MODE=$mode OUTPUT=$output KOBALT_VERBOSE_DIAGNOSTICS=$mode KOBALT_UPDATE_TEST_SERVER=ON \
                bash cmake/kobo/build.sh "$target" --check
        done
    done
    if TARGET=qt5 MODE=ON OUTPUT="$PWD/build/kobuild" KOBALT_VERBOSE_DIAGNOSTICS=ON KOBALT_UPDATE_TEST_SERVER=ON \
        EXIT_STATUS=17 bash cmake/kobo/build.sh qt5 --check; then exit 1; else [[ $? == 17 ]]; fi
)

# Local configuration is mandatory even when the URL is already exported.
if env -u GITHUB_ACTIONS -u KOBALT_CONTAINER_BUILD_ORIGIN KOBALT_UPDATE_API_URL=https://kobo.example.org/ota \
    cmake -DOTA_VARIABLE=KOBALT_UPDATE_API_URL -P "$exported/cmake/build-config.cmake" > "$scratch/error" 2>&1; then
    echo 'Local build accepted a missing .env' >&2; exit 1
fi
grep -F 'Local Kobalt builds require an ignored .env file' "$scratch/error" > /dev/null
printf '%s\n' 'KOBALT_UPDATE_API_URL=https://kobo.example.org/ota' 'KOBALT_ANDROID_UPDATE_API_URL=NULL' > "$scratch/ota-settings"
cat > "$scratch/check-ota-settings.cmake" <<'CMAKE'
include("${SCRIPT}")
kobalt_ota_setting("${SETTINGS}" KOBALT_UPDATE_API_URL kobo)
kobalt_ota_setting("${SETTINGS}" KOBALT_ANDROID_UPDATE_API_URL android)
if(NOT kobo STREQUAL EXPECTED_KOBO OR NOT android STREQUAL "")
    message(FATAL_ERROR "Unexpected OTA settings")
endif()
CMAKE
env -u KOBALT_UPDATE_API_URL -u KOBALT_ANDROID_UPDATE_API_URL cmake \
    "-DSCRIPT=$root/cmake/build-config.cmake" "-DSETTINGS=$scratch/ota-settings" \
    -DEXPECTED_KOBO=https://kobo.example.org/ota -P "$scratch/check-ota-settings.cmake"
env -u KOBALT_ANDROID_UPDATE_API_URL KOBALT_UPDATE_API_URL= cmake \
    "-DSCRIPT=$root/cmake/build-config.cmake" "-DSETTINGS=$scratch/ota-settings" \
    -DEXPECTED_KOBO= -P "$scratch/check-ota-settings.cmake"
# HTTP is limited to a Kobo trial on a private IPv4 address or loopback.
for address in 10.1.2.3 172.16.0.1 172.31.1.1 192.168.1.40 127.0.0.1; do
    KOBALT_UPDATE_API_URL="http://$address:8080/ota/trial/test" cmake \
        -DOTA_VARIABLE=KOBALT_UPDATE_API_URL -P "$exported/cmake/build-config.cmake" >/dev/null
done
for url in 192.168.1.40:8080/ota 192.168.1.40:8080/ota/trial/../stable \
        172.32.0.1:8080/ota/trial/test 10.1.1.260:8080/ota/trial/test 10.0.0.1:65536/ota/trial/test \
        192.0168.1.40:80/ota/trial/test example.org:8080/ota/trial/test 8.8.8.8:8080/ota/trial/test; do
    if KOBALT_UPDATE_API_URL="http://$url" cmake -DOTA_VARIABLE=KOBALT_UPDATE_API_URL \
        -P "$exported/cmake/build-config.cmake" > "$scratch/error" 2>&1; then
        echo "Unexpected HTTP URL accepted: $url" >&2; exit 1
    fi
done
if KOBALT_ANDROID_UPDATE_API_URL=http://192.168.1.40:8080/ota/trial/test cmake \
    -DOTA_VARIABLE=KOBALT_ANDROID_UPDATE_API_URL -P "$exported/cmake/build-config.cmake" > "$scratch/error" 2>&1; then
    echo 'Android accepted HTTP' >&2; exit 1
fi
# Stop official packaging before starting the SDK without a URL.
if env -u KOBALT_UPDATE_API_URL KOBALT_LOAD_LOCK_HELD=1 CONTAINER_ENGINE="$scratch/unused" \
    bash "$exported/cmake/kobo/build.sh" qt5 > "$scratch/error" 2>&1; then
    echo 'Public Kobo package accepted a missing OTA URL' >&2; exit 1
fi
grep -F 'Set KOBALT_UPDATE_API_URL to the official HTTPS OTA URL' "$scratch/error" > /dev/null
if cmake -DOTA_REQUIRED=ON -DOTA_CONFIGURED=OFF -P cmake/kobo/package.cmake > "$scratch/error" 2>&1; then
    echo 'Direct Kobo packaging accepted a missing OTA URL' >&2; exit 1
fi
grep -F 'Set KOBALT_UPDATE_API_URL' "$scratch/error" > /dev/null
# Both release entry points must reject ARM64-only builds before calling Docker.
reject_arm64_release() {
    if env -u QT_ANDROID_ARMV7_PATH CI=true KOBALT_ANDROID_RELEASE=1 \
        bash "$@" > "$scratch/error" 2>&1; then
        echo "$* accepted an ARM64-only release" >&2; exit 1
    fi
    grep -F 'Set QT_ANDROID_ARMV7_PATH' "$scratch/error" > /dev/null
}
reject_arm64_release cmake/android/build.sh
reject_arm64_release cmake/android/build.sh --unsigned
reject_arm64_release tools/ci/build.sh android
reject_arm64_release tools/ci/build.sh android --unsigned
export QT_ANDROID_ARMV7_PATH="$scratch/qt-armv7"
mkdir -p "$QT_ANDROID_ARMV7_PATH/lib/cmake/Qt6"
touch "$QT_ANDROID_ARMV7_PATH/lib/cmake/Qt6/qt.toolchain.cmake" "$QT_ANDROID_ARMV7_PATH/lib/libQt6Sensors_armeabi-v7a.so"
if env -u KOBALT_ANDROID_UPDATE_API_URL KOBALT_ANDROID_RELEASE=1 CONTAINER_ENGINE="$scratch/unused" \
    bash "$exported/cmake/android/build.sh" > "$scratch/error" 2>&1; then
    echo 'Public Android release accepted a missing OTA URL' >&2; exit 1
fi
grep -F 'Set KOBALT_ANDROID_UPDATE_API_URL to the official HTTPS OTA URL' "$scratch/error" > /dev/null
for name in KOBALT_UPDATE_API_URL KOBALT_ANDROID_UPDATE_API_URL; do
    [[ $(env "$name=NULL" GITHUB_REPOSITORY=fixture/kobalt cmake "-DOTA_VARIABLE=$name" -DOTA_REQUIRED=ON \
        -P "$exported/cmake/build-config.cmake") == 'other ' ]]
    if env "$name=NULL" cmake "-DOTA_VARIABLE=$name" -DOTA_REQUIRED=ON \
        -P "$exported/cmake/build-config.cmake" > "$scratch/error" 2>&1; then
        echo "Official package accepted NULL for $name" >&2; exit 1
    fi
    grep -F "Set $name to the official HTTPS OTA URL" "$scratch/error" > /dev/null
done
touch "$scratch/fixture-keystore"
KOBALT_ANDROID_RELEASE=1 KOBALT_ANDROID_UPDATE_API_URL=https://android.example.org/ota \
    KOBALT_ANDROID_KEYSTORE="$scratch/fixture-keystore" KOBALT_ANDROID_KEY_ALIAS=fixture \
    KOBALT_ANDROID_KEYSTORE_PASSWORD=fixture KOBALT_ANDROID_KEY_PASSWORD=fixture KOBALT_ANDROID_CERT_SHA256=fixture \
    CONTAINER_ENGINE="$scratch/container-engine" KOBALT_TEST_ENGINE_LOG="$scratch/android-ota.log" \
    bash "$exported/cmake/android/build.sh"
grep -Fx 'https://android.example.org/ota' "$scratch/android-ota.log" > /dev/null
echo 'PASS: public OTA build configuration'

# Direct builds enable diagnostics; an explicit release choice must survive
# container launch, and diagnostic targets must stay verbose in either mode.
export KOBALT_UPDATE_API_URL=https://kobo.example.org/ota JOBS=2
for target in qt5 qt6; do
    for mode in default ON OFF; do
        log="$scratch/diagnostics-$target-$mode.log"
        if [[ $mode == default ]]; then
            env -u KOBALT_VERBOSE_DIAGNOSTICS CONTAINER_ENGINE="$scratch/container-engine" \
                KOBALT_TEST_ENGINE_LOG="$log" bash "$exported/cmake/kobo/build.sh" "$target"
            expected=ON
        else
            KOBALT_VERBOSE_DIAGNOSTICS=$mode CONTAINER_ENGINE="$scratch/container-engine" \
                KOBALT_TEST_ENGINE_LOG="$log" bash "$exported/cmake/kobo/build.sh" "$target"
            expected=$mode
        fi
        grep -F -- '-DKOBALT_VERBOSE_DIAGNOSTICS="$6"' "$log" > /dev/null
        grep -F "kobalt-build $target 2 fffffff OFF arm64 fixture-sdk $expected" "$log" > /dev/null
    done
    KOBALT_VERBOSE_DIAGNOSTICS=OFF CONTAINER_ENGINE="$scratch/container-engine" \
        KOBALT_TEST_ENGINE_LOG="$scratch/diagnostic-target.log" bash "$exported/cmake/kobo/build.sh" "$target-diagnostic"
    grep -F "kobalt-build $target-diagnostic 2 fffffff OFF arm64 fixture-sdk ON" "$scratch/diagnostic-target.log" > /dev/null
done
if KOBALT_VERBOSE_DIAGNOSTICS=invalid CONTAINER_ENGINE="$scratch/container-engine" \
    bash "$exported/cmake/kobo/build.sh" qt5 > "$scratch/error" 2>&1; then
    echo 'Accepted an invalid diagnostic mode' >&2; exit 1
fi
echo 'PASS: direct and release diagnostic build modes'
if env -u KOBALT_RELEASE_VERSION -u KOBALT_ANDROID_KEYSTORE KOBALT_ANDROID_RELEASE=1 \
    KOBALT_ANDROID_UPDATE_API_URL=https://android.example.org/ota \
    CONTAINER_ENGINE="$scratch/container-engine" bash "$exported/cmake/android/build.sh" > "$scratch/error" 2>&1; then
    echo 'Release export accepted a missing keystore' >&2; exit 1
fi
grep -F 'Missing KOBALT_ANDROID_KEYSTORE' "$scratch/error" > /dev/null
CI=true KOBALT_PLATFORM_CCACHE=1 CCACHE_MAXSIZE=600M KOBALT_ANDROID_RELEASE=1 KOBALT_ANDROID_UPDATE_API_URL=https://android.example.org/ota \
    CONTAINER_ENGINE="$scratch/container-engine" KOBALT_TEST_ENGINE_LOG="$scratch/unsigned.log" \
    bash "$exported/cmake/android/build.sh" --unsigned
grep -F 'CMAKE_CXX_COMPILER_LAUNCHER=/work/build/ci-bin/ccache' "$scratch/unsigned.log" > /dev/null
grep -F 'CCACHE_MAXSIZE=600M' "$scratch/unsigned.log" > /dev/null
grep -F 'KOBALT_UNSIGNED=1' "$scratch/unsigned.log" > /dev/null
grep -F 'QT_ANDROID_ARMV7_PATH=/qt-armv7' "$scratch/unsigned.log" > /dev/null
unset QT_ANDROID_ARMV7_PATH
if grep -q 'KEYSTORE\|KEY_PASSWORD' "$scratch/unsigned.log"; then echo 'Unsigned job received signing configuration' >&2; exit 1; fi
# The same metadata reader is used by native CMake configuration.
cat > "$scratch/provenance.cmake" <<'CMAKE'
include("$ENV{KOBALT_TEST_EXPORT}/cmake/source-info.cmake")
kobalt_source_info("$ENV{KOBALT_TEST_EXPORT}")
if(NOT KOBALT_COMMIT STREQUAL "fffffff" OR KOBALT_COMMIT_MODIFIED)
    message(FATAL_ERROR "Native configuration lost exported provenance")
endif()
CMAKE
KOBALT_TEST_EXPORT="$exported" cmake -P "$scratch/provenance.cmake"
printf '{"commit":"invalid","version":"v9.8.7-beta.6"}\n' > "$exported/source-info.json"
if cmake -P "$exported/cmake/source-info.cmake" > "$scratch/error" 2>&1; then
    echo 'Accepted invalid source provenance' >&2; exit 1
fi
rm "$exported/source-info.json"
if cmake -P "$exported/cmake/source-info.cmake" > "$scratch/error" 2>&1; then
    echo 'Unversioned source accepted a missing build number' >&2; exit 1
fi
grep -F 'Kobalt versioning requires a Git checkout or source-info.json' "$scratch/error" > /dev/null
echo 'PASS: Git-free source provenance, release versions and launchers'
# An incremental desktop build refreshes both the revision and its modified flag.
(
    unset GITHUB_REF KOBALT_RESOLVED_VERSION
    mkdir -p "$scratch/stamp/tools/ci" "$scratch/stamp/cmake" "$scratch/stamp/src/support" "$scratch/stamp/assets"
    cp cmake/{source-info.cmake,release-version.cmake} "$scratch/stamp/cmake/"
    cp tools/ci/version.sh "$scratch/stamp/tools/ci/"
    cp src/support/build_info.h.in "$scratch/stamp/src/support/"
    cd "$scratch/stamp"
    git init -q
    git config user.name Fixture
    git config user.email fixture@example.invalid
    git config commit.gpgsign false
    printf '{"targetVersion":"1.0"}\n' > assets/manifest.json
    cat > CMakeLists.txt <<'CMAKE'
cmake_minimum_required(VERSION 3.22)
project(stamp NONE)
include(cmake/source-info.cmake)
kobalt_desktop_build_info("${CMAKE_CURRENT_SOURCE_DIR}")
include(cmake/release-version.cmake)
kobalt_release_version(version "${CMAKE_CURRENT_SOURCE_DIR}")
file(CONFIGURE OUTPUT version.txt CONTENT "${version}\n")
CMAKE
    touch source
    git add .
    git -c core.hooksPath=/dev/null commit -qm initial
    cmake -S . -B "$scratch/stamp-build"
    check_stamp() {
        cmake --build "$scratch/stamp-build" --target kobalt-build-info
        grep -F "kobaltCommit = \"$(git rev-parse --short HEAD)\"" "$scratch/stamp-build/build_info.h"
        grep -F "#define KOBALT_COMMIT_MODIFIED $1" "$scratch/stamp-build/build_info.h"
        [[ $(cat "$scratch/stamp-build/version.txt") == "$2" ]]
    }
    check_stamp 0 v1.0-nightly.1
    [[ $(GITHUB_REF=refs/heads/develop bash tools/ci/version.sh) == v1.0-nightly.1 ]]
    echo changed > source
    check_stamp 1 v1.0-nightly.1
    [[ $(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake) == 1 ]]
    git tag v1.0-beta.1
    git tag unrelated
    check_stamp 1 v1.0-beta.1
    [[ $(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake) == 1 ]]
    git -c core.hooksPath=/dev/null commit -qam changed
    check_stamp 0 v1.0-nightly.2
    [[ $(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake) == 2 ]]
    git tag -a v1.0-beta.2 -m release
    check_stamp 0 v1.0-beta.2
    [[ $(KOBALT_SOURCE_TAGS= cmake -DPRINT_VERSION=ON -DKOBALT_BUILD_NUMBER=83 -P cmake/source-info.cmake) == v1.0-nightly.83 ]]
    [[ $(KOBALT_SOURCE_TAGS=v1.0-beta.3 cmake -DPRINT_VERSION=ON -P cmake/source-info.cmake) == v1.0-beta.3 ]]
    [[ $(GITHUB_REF=refs/tags/v1.0-beta.2 bash tools/ci/version.sh) == v1.0-beta.2 ]]
    if GITHUB_REF=refs/tags/v1.0-beta.1 bash tools/ci/version.sh > "$scratch/error" 2>&1; then
        echo 'Accepted a triggering tag for another commit' >&2; exit 1
    fi
    grep -F 'does not identify this checkout' "$scratch/error" > /dev/null
    [[ $(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake) == 2 ]]
    git checkout -qb side HEAD~1
    git -c core.hooksPath=/dev/null commit --allow-empty -qm side
    git checkout -q -
    git -c core.hooksPath=/dev/null merge -q --no-ff side -m merge
    [[ $(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake) == 3 ]]
    check_stamp 0 v1.0-nightly.3
)
# Release assets have readable labels and stable download filenames.
mkdir -p "$scratch/bin" "$scratch/draft/build/release"
cat > "$scratch/bin/gh" <<'SH'
#!/bin/bash
if [[ $1 == release && $2 == view ]]; then
    printf 'true\n'
elif [[ $1 == release && $2 == upload ]]; then
    printf '%s\n' "$@" > "$KOBALT_TEST_GH_LOG"
else
    exit 1
fi
SH
chmod +x "$scratch/bin/gh"
for name in Kobalt-qt5.zip Kobalt-qt6.zip Kobalt-android-universal.apk Kobalt-kindle-universal.zip Kobalt-kindle-universal.zip.sha256 Kobalt-pocketbook-universal.zip Kobalt-sources.tar.gz \
    Kobalt-android-universal.apk.signing.txt build-android.json build-kindle.json build-pocketbook.json build-qt5.json build-qt6.json; do
    printf 'fixture\n' > "$scratch/draft/build/release/$name"
done
for version in v1.0-beta.4 v1.2.3; do
    (
        cd "$scratch/draft"
        PATH="$scratch/bin:$PATH" KOBALT_TEST_GH_LOG="$scratch/gh.log" \
            KOBALT_RELEASE_VERSION="$version" GITHUB_REF="refs/tags/$version" \
            bash "$root/tools/ci/draft-release.sh"
    )
    diff -u - "$scratch/gh.log" <<EOF
release
upload
$version
build/release/Kobalt-android-universal.apk#Kobalt for Android
build/release/Kobalt-android-universal.apk.signing.txt#Android signing report
build/release/Kobalt-kindle-universal.zip#Kobalt for Kindle
build/release/Kobalt-kindle-universal.zip.sha256#Kindle package checksum
build/release/Kobalt-pocketbook-universal.zip#Kobalt for PocketBook
build/release/Kobalt-qt5.zip#Kobalt for Kobo OS 4
build/release/Kobalt-qt6.zip#Kobalt for Kobo OS 6
build/release/Kobalt-sources.tar.gz#Source code and dependencies
build/release/build-android.json#Android build metadata
build/release/build-kindle.json#Kindle build metadata
build/release/build-pocketbook.json#PocketBook build metadata
build/release/build-qt5.json#Kobo OS 4 build metadata
build/release/build-qt6.json#Kobo OS 6 build metadata
build/release/SHA256SUMS#SHA-256 checksums
--clobber
EOF
done
echo 'PASS: release helper syntax, versions, source pins and missing signing key'
# Changes to bundled native libraries require a fresh notice audit.
mkdir -p "$scratch/apk/lib/arm64-v8a"
while IFS= read -r library; do
    printf 'fixture\n' > "$scratch/apk/lib/arm64-v8a/$library"
done < <(jq -r '.native_libraries[]' dependencies/android-runtime.json)
(cd "$scratch/apk" && cmake -E tar cf "$scratch/notices.apk" --format=zip lib)
bash cmake/android/check-notices.sh "$scratch/notices.apk"
if bash cmake/android/check-notices.sh "$scratch/notices.apk" --universal > "$scratch/error" 2>&1; then
    echo 'Universal package check accepted an ARM64-only APK' >&2; exit 1
fi
mkdir -p "$scratch/apk/lib/armeabi-v7a"
for library in "$scratch/apk/lib/arm64-v8a/"*; do
    name=${library##*/}
    cp "$library" "$scratch/apk/lib/armeabi-v7a/${name/arm64-v8a/armeabi-v7a}"
done
(cd "$scratch/apk" && cmake -E tar cf "$scratch/universal.apk" --format=zip lib)
bash cmake/android/check-notices.sh "$scratch/universal.apk" --universal
rm "$scratch/apk/lib/armeabi-v7a/libssl_3.so"
(cd "$scratch/apk" && cmake -E tar cf "$scratch/missing-armv7.apk" --format=zip lib)
if bash cmake/android/check-notices.sh "$scratch/missing-armv7.apk" --universal > "$scratch/error" 2>&1; then
    echo 'Universal package check accepted missing ARMv7 OpenSSL' >&2; exit 1
fi
rm "$scratch/apk/lib/arm64-v8a/libc++_shared.so"
(cd "$scratch/apk" && cmake -E tar cf "$scratch/missing-runtime.apk" --format=zip lib/arm64-v8a)
if bash cmake/android/check-notices.sh "$scratch/missing-runtime.apk" > "$scratch/error" 2>&1; then
    echo 'Notice check accepted a changed APK runtime' >&2; exit 1
fi
# Direct builds and CI assembly use the same signer. Substitute only the SDK
# tools so an incomplete input or output cannot reach the next step.
(
    export ANDROID_HOME="$scratch/android-signing" KOBUILD_ANDROID_BUILD_TOOLS=fixture
    export KOBALT_ANDROID_KEYSTORE="$scratch/fixture-keystore" KOBALT_ANDROID_KEY_ALIAS=fixture
    export KOBALT_ANDROID_KEYSTORE_PASSWORD=fixture KOBALT_ANDROID_KEY_PASSWORD=fixture
    export KOBALT_ANDROID_CERT_SHA256=0000000000000000000000000000000000000000000000000000000000000000
    export sign_log="$scratch/sign.log"
    tools="$ANDROID_HOME/build-tools/fixture"
    mkdir -p "$tools"
    cat > "$tools/zipalign" <<'SH'
#!/bin/bash
if [[ $1 == -f ]]; then cp "$5" "$6"; fi
SH
    cat > "$tools/apksigner" <<'SH'
#!/bin/bash
set -eu
if [[ $1 == sign ]]; then
    touch "$sign_log"
    while [[ $1 != --out ]]; do shift; done
    cp "${fixture_output:-$3}" "$2"
else
    echo "Signer #1 certificate SHA-256 digest: $KOBALT_ANDROID_CERT_SHA256"
fi
SH
    chmod +x "$tools/zipalign" "$tools/apksigner"
    # The signing runner must match the pinned SDK, including the JAR and
    # native library loaded by the two command-line tools.
    mkdir -p "$tools/lib" "$tools/lib64"
    touch "$tools/lib/apksigner.jar" "$tools/lib64/libc++.so"
    identity=$(bash tools/ci/android-signing-tools.sh)
    for file in apksigner zipalign lib/apksigner.jar lib64/libc++.so; do
        cp -p "$tools/$file" "$tools/original"
        echo '# changed' >> "$tools/$file"
        [[ $(bash tools/ci/android-signing-tools.sh) != "$identity" ]]
        mv "$tools/original" "$tools/$file"
    done
    [[ $(bash tools/ci/android-signing-tools.sh) == "$identity" ]]
    output="$scratch/Kobalt-android-universal.apk"
    for bad in notices missing-armv7; do
        if bash cmake/android/sign-apk.sh "$scratch/$bad.apk" "$output" > "$scratch/error" 2>&1; then
            echo 'Signed an incomplete runtime' >&2; exit 1
        fi
        grep -F 'APK runtime changed' "$scratch/error" > /dev/null
        [[ ! -e $sign_log && ! -e $output ]]
    done
    if fixture_output="$scratch/missing-armv7.apk" bash cmake/android/sign-apk.sh \
        "$scratch/universal.apk" "$output" > "$scratch/error" 2>&1; then
        echo 'Exported an incomplete signed runtime' >&2; exit 1
    fi
    grep -F 'APK runtime changed' "$scratch/error" > /dev/null
    [[ -e $sign_log && ! -e $output && ! -e $output.signing.txt ]]
    bash cmake/android/sign-apk.sh "$scratch/universal.apk" "$output"
    cmp "$scratch/universal.apk" "$output"
    [[ -s $output.signing.txt ]]
)
# Verify that the staged runtime manifest receives the tag version.
mkdir "$scratch/assets-project"
cat > "$scratch/assets-project/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.22)
project(ReleaseAssets NONE)
include("$ENV{KOBALT_TEST_ROOT}/dependencies/cache.cmake")
add_subdirectory("$ENV{KOBALT_TEST_ROOT}/assets" assets)
file(READ "${KOBALT_ASSETS}/manifest.json" manifest)
string(JSON actual GET "${manifest}" version)
if(NOT actual STREQUAL "v9.8.7-beta.6" OR NOT KOBALT_VERSION STREQUAL actual)
    message(FATAL_ERROR "Runtime manifest did not receive the release version")
endif()
set(expected "${KOBALT_ASSETS}/manifest.json")
string(JSON count LENGTH "${manifest}" files)
math(EXPR last "${count} - 1")
foreach(index RANGE ${last})
    string(JSON path GET "${manifest}" files ${index} path)
    list(APPEND expected "${KOBALT_ASSETS}/${path}")
endforeach()
if(NOT KOBALT_ASSET_INPUTS STREQUAL expected)
    message(FATAL_ERROR "Package inputs differ from the staged runtime manifest")
endif()
CMAKE
KOBALT_RESOLVED_VERSION=v9.8.7-beta.6 cmake -S "$scratch/assets-project" -B "$scratch/assets-build" > "$scratch/configure.log"
# CI runs on Linux with GNU tar, as do the package builders.
if tar --version 2>/dev/null | head -n 1 | grep -q 'GNU tar'; then
    for target in qt5 qt6; do
        if [[ $target == qt5 ]]; then member=usr/local/Kobo/imageformats/libkobalt.so; installer=KoboRoot.tgz
        else member=imageformats/libkobalt.so; installer=Kobo.tgz; fi
        mkdir -p "$scratch/package/$(dirname "$member")" "$scratch/zip/.kobo"
        printf 'fixture\n' > "$scratch/package/$member"
        current="$scratch/zip/.adds/kobalt/releases/current"
        mkdir -p "$current/package/libraries"
        printf '%s\n' '{}' > "$current/manifest.json"
        cp "$scratch/package/$member" "$current/package/libraries/kobalt.so"
        for owner in 0 501; do
            tar --format=gnu --owner="$owner" --group="$owner" --mode=0755 -czf "$scratch/zip/.kobo/$installer" -C "$scratch/package" "$member"
            (cd "$scratch/zip" && cmake -E tar cf "$scratch/package-$target.zip" --format=zip .kobo .adds)
            if bash cmake/kobo/check-package.sh "$scratch/package-$target.zip" "$target" > "$scratch/package.log" 2>&1; then
                [[ $owner == 0 ]] || { echo 'Accepted a non-root package' >&2; exit 1; }
            else
                [[ $owner != 0 ]] || { cat "$scratch/package.log"; exit 1; }
            fi
        done
        rm "$scratch/zip/.kobo/$installer"
    done
else
    echo 'SKIP: archive ownership regression needs GNU tar (runs in Linux CI)'
fi
echo 'PASS: runtime tag version and package ownership regression'

# Validation lanes: with enough cores they overlap and share the cores; with
# few they take turns; a failing lane fails the run.
lanes="$scratch/lanes"
mkdir -p "$lanes/tools/ci" "$lanes/cmake/kobo"
cp tools/ci/validate.sh "$lanes/tools/ci/"
cp cmake/load-lock.cmake "$lanes/cmake/"
export KOBALT_LOAD_DIRECTORY="$scratch/load"
unset JOBS KOBALT_DOCKER_CPUS KOBALT_VALIDATE_PARALLEL KOBALT_LOAD_LOCK_HELD LANE_WAIT
# No container engine: the CPU share follows the core count only.
export CONTAINER_ENGINE=false
cat > "$lanes/lane.sh" <<'SH'
#!/bin/bash
set -eu
printf '%s start %s %s\n' "$1" "${JOBS:-}" "${KOBALT_DOCKER_CPUS:-}" >> "$LANE_LOG"
case "${LANE_WAIT:-}:$1" in
    overlap:linux|overlap:kobo-qt5)
        # Both lanes must start before either can finish.
        until grep -q '^linux start ' "$LANE_LOG" && grep -q '^kobo-qt5 start ' "$LANE_LOG"; do
            (( SECONDS < 10 )) || { echo 'Lanes did not overlap' >&2; exit 1; }
            sleep 0.05
        done ;;
    stop:*) sleep 10 ;;  # The test sends TERM as soon as both lanes start.
    evaluation:kobo-qt5)
        until [[ -e "$LANE_LOG.locked" ]]; do
            (( SECONDS < 10 )) || { echo 'Evaluation did not start' >&2; exit 1; }
            sleep 0.05
        done ;;
esac
echo "$1 end" >> "$LANE_LOG"
[[ "${FAIL_LANE:-}" != "$1" ]]
SH
printf '#!/bin/bash\nbash "%s" linux\n' "$lanes/lane.sh" > "$lanes/tools/ci/native-tests.sh"
printf '#!/bin/bash\nbash "%s" kobo-$1\n' "$lanes/lane.sh" > "$lanes/cmake/kobo/build.sh"
for cpus in 16 4; do
    export LANE_LOG="$scratch/lanes-$cpus.log"
    : > "$LANE_LOG"
    mode=serial
    if [[ $cpus == 16 ]]; then mode=overlap; fi
    LANE_WAIT=$mode KOBALT_VALIDATE_CPUS=$cpus bash "$lanes/tools/ci/validate.sh" linux kobo > "$scratch/validate.log" 2>&1 || { cat "$scratch/validate.log"; exit 1; }
    if [[ $cpus == 16 ]]; then
        grep -q '^linux start 4 $' "$LANE_LOG" && grep -q '^kobo-qt5 start 4 4$' "$LANE_LOG" \
            || { echo 'Lanes did not get a quarter of the cores' >&2; cat "$LANE_LOG"; exit 1; }
    else
        [[ $(cut -d' ' -f1,2 "$LANE_LOG") == $'linux start\nlinux end\nkobo-qt5 start\nkobo-qt5 end\nkobo-qt6 start\nkobo-qt6 end' ]] \
            || { echo 'Lanes ran out of order on 4 cores' >&2; cat "$LANE_LOG"; exit 1; }
    fi
done
: > "$LANE_LOG"
if FAIL_LANE=kobo-qt6 KOBALT_VALIDATE_CPUS=16 bash "$lanes/tools/ci/validate.sh" linux kobo > "$scratch/validate.log" 2>&1; then
    echo 'A failing lane passed the validation' >&2; exit 1
fi
if bash "$lanes/tools/ci/validate.sh" android > /dev/null 2>&1; then echo 'Accepted an unknown lane' >&2; exit 1; fi
wait_for_lane() {
    local attempt
    for attempt in {1..200}; do
        if grep -q "^$1 start " "$LANE_LOG"; then return 0; fi
        kill -0 "$run" 2>/dev/null || break
        sleep 0.05
    done
    kill -TERM "$run" 2>/dev/null || true
    wait "$run" || true
    cat "$scratch/validate.log" >&2
    echo "$1 did not start" >&2
    exit 1
}
# Stopping the run stops every lane.
: > "$LANE_LOG"
LANE_WAIT=stop KOBALT_VALIDATE_CPUS=16 bash "$lanes/tools/ci/validate.sh" linux kobo > "$scratch/validate.log" 2>&1 &
run=$!
wait_for_lane linux
wait_for_lane kobo-qt5
kill -TERM "$run"
wait "$run" && { echo 'A stopped run passed' >&2; exit 1; }
for _ in $(seq 50); do pgrep -f "$lanes/lane.sh" > /dev/null || break; sleep 0.05; done
if pgrep -f "$lanes/lane.sh" > /dev/null; then echo 'A lane kept running after the run stopped' >&2; exit 1; fi
grep -q ' end$' "$LANE_LOG" && { echo 'A lane finished after the run stopped' >&2; exit 1; }
# An evaluation that starts during the run waits for it. A Kobo build in the
# run must not register again: it would wait for the evaluation, which waits
# for the run.
printf '#!/bin/bash\nexec 3< <(cmake "-DROOT=$PWD" "-DOWNER=$$" "-DLOAD_LOCK_HELD=${KOBALT_LOAD_LOCK_HELD:-}" "-DKOBALT_LOAD_DIRECTORY=$KOBALT_LOAD_DIRECTORY" -P cmake/load-lock.cmake)\nread -r registered <&3\nbash "%s" kobo-$1\n' "$lanes/lane.sh" > "$lanes/cmake/kobo/build.sh"
cat > "$scratch/evaluation.cmake" <<'CMAKE'
set(KOBALT_LOAD_DIRECTORY "$ENV{KOBALT_LOAD_DIRECTORY}")
include("$ENV{KOBALT_LANES}/cmake/load-lock.cmake")
kobalt_lock_evaluation("$ENV{KOBALT_LANES}")
file(TOUCH "$ENV{LANE_LOG}.locked")
kobalt_wait_for_builds("$ENV{KOBALT_LANES}")
CMAKE
: > "$LANE_LOG"
LANE_WAIT=evaluation KOBALT_VALIDATE_CPUS=4 bash "$lanes/tools/ci/validate.sh" kobo > "$scratch/validate.log" 2>&1 &
run=$!
wait_for_lane kobo-qt5
KOBALT_LANES=$lanes cmake -P "$scratch/evaluation.cmake" > /dev/null 2>&1 &
evaluation=$!
for _ in $(seq 30); do kill -0 "$run" 2> /dev/null || kill -0 "$evaluation" 2> /dev/null || break; sleep 1; done
if kill -0 "$run" 2> /dev/null || kill -0 "$evaluation" 2> /dev/null; then
    kill "$run" "$evaluation" 2> /dev/null
    echo 'The validation run and an evaluation waited for each other' >&2; exit 1
fi
wait "$run" || { cat "$scratch/validate.log"; exit 1; }
wait "$evaluation"
echo 'PASS: validation lanes'
