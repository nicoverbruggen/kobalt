#!/bin/bash
# Builds and runs the full native test suite on Linux, in the prepared kobuild
# Linux image. CI compiles packages in parallel. Set KOBALT_LINUX_IMAGE to
# use another prepared image, such as a local kobuild build; it is not pulled.
set -euo pipefail
mode=${1:-all}
case "$mode" in all|build|test|paired) ;; *) echo 'Expected all, build, test or paired' >&2; exit 2 ;; esac
shard=${KOBALT_TEST_SHARD:-1}
shards=${KOBALT_TEST_SHARDS:-1}
[[ "$shard" =~ ^[1-9][0-9]*$ && "$shards" =~ ^[1-9][0-9]*$ && "$shard" -le "$shards" ]] || { echo 'Invalid test shard' >&2; exit 2; }
compiler_cache=${KOBALT_COMPILER_CACHE:-0}
[[ "$compiler_cache" == 0 || "$compiler_cache" == 1 ]] || exit 2
linker=${KOBALT_NATIVE_LINKER:-default}
[[ "$linker" == default || "$linker" == lld ]] || exit 2
autogen=${KOBALT_NATIVE_AUTOGEN_DEPENDS:-ON}
[[ "$autogen" == ON || "$autogen" == OFF ]] || exit 2
sanitize=${KOBALT_NATIVE_SANITIZE:-0}
case "$sanitize" in
    0) configure=linux; build=linux-tests ;;
    1)
        configure=linux-sanitize
        build=linux-sanitize
        if [[ "$shards" != 1 || "${KOBALT_BENCHMARK_LINKERS:-0}" != 0 ]]; then
            echo 'Sanitizer checks require one shard and no linker benchmark' >&2
            exit 2
        fi
        ;;
    *) echo 'KOBALT_NATIVE_SANITIZE must be 0 or 1' >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/../.." && pwd -P)
cd "$root"
source "$root/cmake/build-container.sh"
if [[ "$mode" != test ]]; then
    load_build_config "$root"
fi
# Tags require every variant, including manual runs on a tag. Branch CI
# keeps representative variants; local runs may select either mode.
case "${GITHUB_REF:-}" in
    refs/tags/*) variants=1 ;;
    refs/heads/*) variants=0 ;;
    *) variants=${KOBALT_TEST_ALL_VARIANTS:-0} ;;
esac
[[ "$variants" == 0 || "$variants" == 1 ]] || { echo 'KOBALT_TEST_ALL_VARIANTS must be 0 or 1' >&2; exit 2; }
if [[ $mode == paired && ( $variants != 1 || $shards != 1 || $sanitize != 0 || -n ${CI:-} ) ]]; then
    echo 'The paired Linux checks require local, unsharded, all-variant validation with mac' >&2
    exit 2
fi
echo "Native test variants: $([[ $variants == 1 ]] && echo all || echo representative)"
engine=${CONTAINER_ENGINE:-docker}
image=${KOBALT_LINUX_IMAGE:-}
if [[ -z "$image" ]]; then
    image=$(sh cmake/sdk-image.sh linux)
    "$engine" pull "$image"
fi
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}')
cache=$("${CMAKE_COMMAND:-cmake}" -P dependencies/cache.cmake)
mkdir -p "$cache"
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
work=/work
mounts=(--volume "$cache:/dependency-cache")
if [[ -f $root/.git ]]; then
    # Keep absolute and relative worktree pointers valid without exposing sibling checkouts.
    work=$root
    common=$(git rev-parse --path-format=absolute --git-common-dir)
    mounts+=(--volume "$common:$common:ro" -e GIT_OPTIONAL_LOCKS=0)
fi
"$engine" run --init --rm --pull=never --user "$(id -u):$(id -g)" -e HOME=/tmp -e KOBALT_TEST_ALL_VARIANTS="$variants" \
    -e KOBALT_CONTAINER_BUILD_ORIGIN="${KOBALT_CONTAINER_BUILD_ORIGIN:-}" \
    -e GITHUB_REF="${GITHUB_REF:-}" \
    -e KOBALT_BENCHMARK_LINKERS="${KOBALT_BENCHMARK_LINKERS:-0}" \
    -e "CCACHE_DIR=$work/build/ccache" -e CCACHE_MAXSIZE=1500M -e CCACHE_COMPILERCHECK=content \
    --volume "$root:$work" "${mounts[@]}" \
    --workdir "$work" "$image" bash -euc '
        jobs=$1; sdk_id=$2; mode=$3; compiler_cache=$4; linker=$5; autogen=$6; shard=$7; shards=$8
        configure=$9; build=${10}; use_plan=${11}
        if [[ "$mode" != test ]]; then
            options=(-DCMAKE_AUTOGEN_ORIGIN_DEPENDS="$autogen")
            if [[ "$compiler_cache" == 1 ]]; then
                command -v ccache
                options+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
                ccache --zero-stats
            else
                options+=(-DCMAKE_C_COMPILER_LAUNCHER= -DCMAKE_CXX_COMPILER_LAUNCHER=)
            fi
            # The disposable builder ships only a test runtime. Avoid writing
            # debug sections to every executable and stripping them again.
            link_flags() {
                local flags=
                if [[ "$1" == lld ]]; then flags=-fuse-ld=lld; fi
                if [[ "$mode" == build && "$configure" == linux ]]; then
                    flags="${flags:+$flags }-Wl,--strip-debug"
                fi
                echo "$flags"
            }
            flags=$(link_flags "$linker")
            options+=(-DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags")
            started=$SECONDS
            cmake --preset "$configure" -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_DEPENDENCY_JOBS="$jobs" -DKOBALT_SDK_ID="$sdk_id" "${options[@]}"
            echo "Native configure: $((SECONDS - started)) seconds"
            started=$SECONDS
            cmake --build --preset "$build" --parallel "$jobs"
            echo "Native compile/link: $((SECONDS - started)) seconds"
            [[ "$compiler_cache" != 1 ]] || ccache --show-stats --verbose
            if [[ "$KOBALT_BENCHMARK_LINKERS" == 1 ]]; then
                # Alternate linkers on the same runner and compiled objects.
                # No timings from these extra links belong to the normal build.
                for probe in default lld default lld; do
                    probe_flags=$(link_flags "$probe")
                    cmake --preset linux -DCMAKE_EXE_LINKER_FLAGS="$probe_flags" -DCMAKE_SHARED_LINKER_FLAGS="$probe_flags"
                    started=$SECONDS
                    cmake --build --preset linux-tests --parallel "$jobs"
                    echo "Native relink ($probe): $((SECONDS - started)) seconds"
                done
                readelf --string-dump=.comment build/desktop-linux/kobalt-desktop-tests
                cmake --preset linux -DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags"
                cmake --build --preset linux-tests --parallel "$jobs"
            fi
        fi
        if [[ "$mode" == build && "$configure" == linux ]]; then
            ctest --preset linux --show-only=json-v1 > build/native-inventory.json
            # The runner checks the exported HTML with Node outside the SDK.
            KOBALT_TEST_EXPORT_ARCHIVE="$PWD/build/annotations.zip" KOBALT_TEST_TMP_ROOT=$(mktemp -d) \
                ctest --preset linux -R "^model[.]highlight-store$" --no-tests=error
        fi
        if [[ "$mode" != build ]]; then
            # Permission and directory sync checks need a Linux filesystem.
            # The disposable container owns this directory until it exits.
            KOBALT_TEST_TMP_ROOT=$(mktemp -d)
            export KOBALT_TEST_TMP_ROOT
            if [[ "$mode" == paired ]]; then
                ctest --preset linux --show-only=json-v1 > build/validate/linux-tests.json
                ctest --preset linux --parallel "$jobs" -L "^linux-extra$" --no-tests=error
            elif [[ "$configure" == linux-sanitize ]]; then
                ctest --preset "$configure"
            else
                indices="$shard,,$shards"
                if [[ "$mode" == test && "$use_plan" == 1 ]]; then
                    plan="build/desktop-linux/shard-$shard"
                    indices=$(<"$plan")
                    [[ "$indices" =~ ^0,0,1,[1-9][0-9]*(,[1-9][0-9]*)*$ ]] || exit 2
                    timings=build/desktop-linux/Testing/Temporary
                    mkdir -p "$timings"
                    cp "$plan.costs" "$timings/CTestCostData.txt"
                fi
                ctest --preset "$configure" --parallel "$jobs" -I "$indices"
            fi
        fi
    ' native-tests "$jobs" "$sdk_id" "$mode" "$compiler_cache" "$linker" "$autogen" "$shard" "$shards" "$configure" "$build" "${KOBALT_USE_SHARD_PLAN:-0}"
