#!/usr/bin/env bash
# Sourced by the platform launchers. Only explicit setup downloads the host SDK.
require_android_armv7() {
    if [[ ${QT_ANDROID_ARMV7_PATH:-} != /* ||
          ! -f $QT_ANDROID_ARMV7_PATH/lib/cmake/Qt6/qt.toolchain.cmake ||
          ! -f $QT_ANDROID_ARMV7_PATH/lib/libQt6Sensors_armeabi-v7a.so ]]; then
        echo 'Set QT_ANDROID_ARMV7_PATH to the absolute Qt for Android ARMv7 kit path. See doc/building.md#android.' >&2
        return 2
    fi
}

kobuild_environment() {
    export KOBUILD_HOME="${KOBUILD_HOME:-$root/build/reader-sdk}"
    export KOBUILD_BUILD_ROOT="$root/build/kobuild"
    export CMAKE_BUILD_PARALLEL_LEVEL="${JOBS:-${CMAKE_BUILD_PARALLEL_LEVEL:-2}}"
    export KOBALT_DEPENDENCY_JOBS="${KOBALT_DEPENDENCY_JOBS:-$CMAKE_BUILD_PARALLEL_LEVEL}"
    [[ $CMAKE_BUILD_PARALLEL_LEVEL =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
}

use_kobuild() {
    local mode=${KOBALT_BUILD_BACKEND:-auto}
    case $mode in
        container) return 1 ;;
        auto|native) ;;
        *) echo 'KOBALT_BUILD_BACKEND must be auto, native or container' >&2; exit 2 ;;
    esac
    # A missing SDK or a configured container engine must not change compilers.
    if [[ $mode == auto ]]; then
        case $1 in
            android) [[ -z ${KOBALT_ANDROID_IMAGE:-} ]] || return 1 ;;
            kindle) [[ -z ${KOBALT_KINDLE_SDK_IMAGE:-}${KOBALT_KINDLE_SOFTFP_SDK_IMAGE:-} ]] || return 1 ;;
            pocketbook) [[ -z ${KOBALT_POCKETBOOK_SDK_IMAGE:-}${KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE:-} ]] || return 1 ;;
        esac
    fi
    return 0
}

kobuild_ready() {
    local home=${KOBUILD_HOME:-$root/build/reader-sdk}
    local sdk=$home/current commit
    commit=$(sed -n 's/^set(commit \([0-9a-f]*\))$/\1/p' "$root/cmake/install-kobuild.cmake" 2>/dev/null) || return 1
    [[ -n $commit && -f $sdk/commit && $(<"$sdk/commit") == "$commit" &&
       -f $home/kobuild && -f $sdk/version && $(<"$sdk/version") == 1.0.0-rc.2 &&
       -f $sdk/host/platform && $(<"$sdk/host/platform") == "$(uname -s)-$(uname -m)" ]]
}

prepare_kobuild_fonts() (
    # Prefer the same Qt as the desktop build over an unrelated system Qt.
    local host qt
    case $(uname -s) in Darwin) host=mac ;; Linux) host=linux ;; esac
    if [[ -z ${CMAKE_PREFIX_PATH:-} && -f build/desktop-$host/CMakeCache.txt ]]; then
        qt=$(sed -n 's/^Qt6_DIR:PATH=//p' "build/desktop-$host/CMakeCache.txt")
        if [[ -n $qt ]]; then export CMAKE_PREFIX_PATH="$qt/../../.."; fi
    fi
    cmake "-DSETUP=${1:-OFF}" -P cmake/host-fonts.cmake
)

prepare_kobuild() {
    kobuild_environment
    cd "$root"
    cmake -P cmake/install-kobuild.cmake
    prepare_kobuild_fonts ON
    if [[ $1 == --native-android ]]; then
        bash "$KOBUILD_HOME/kobuild" prepare android
    fi
}

lock_kobuild_output() {
    exec 3< <(cmake "-DROOT=$root" "-DOWNER=$$" "-DOUTPUT_DIRECTORY=${2:-$KOBUILD_BUILD_ROOT/$1}" \
        "-DLOAD_LOCK_HELD=${KOBALT_LOAD_LOCK_HELD:-}" -P cmake/load-lock.cmake)
    local registered
    read -r registered <&3 && [[ $registered == registered ]] || { echo 'Cannot lock the native build output' >&2; exit 1; }
}

# RC2 opens the diagnostic filename for its ELF checks. Give it a temporary
# link to the package that Kobalt builds and verifies in this output tree.
build_kobuild_kobo_package() (
    local target=$1 archive=$2
    local directory="$KOBUILD_BUILD_ROOT/$target" diagnostic="Kobalt-nickel-$target-diagnostic.zip"
    if [[ $archive != "$diagnostic" ]]; then
        local alias="$directory/$diagnostic"
        mkdir -p "$directory"
        if [[ ! -L $alias || $(readlink "$alias") != "$archive" ]]; then
            ln -s "$archive" "$alias"
        fi
        trap 'rm -f "$alias"' EXIT
    fi
    bash "$KOBUILD_HOME/kobuild" build "$target"
    [[ -s $directory/$archive && ! -L $directory/$archive ]] || { echo "Missing native Kobo package: $archive" >&2; exit 1; }
)

# Use one lock for both halves of a universal ZIP. The SDK builds into its
# own tree so no CMake cache can switch between Clang and a container SDK.
build_kobuild() {
    kobuild_environment
    cd "$root"
    local family=$1 variant=${2:-release} package id target info number commit modified version
    if ! kobuild_ready; then
        echo 'Run bash platforms/prepare-dependencies.sh --native for this host.' >&2
        exit 2
    fi
    if [[ -z ${KOBALT_FONT_TABLE:-} ]]; then
        prepare_kobuild_fonts
        export KOBALT_FONT_TABLE="$KOBUILD_BUILD_ROOT/font-metadata/bundled_font_data.inc"
    fi
    [[ -s $KOBALT_FONT_TABLE ]] || { echo "Missing font table: $KOBALT_FONT_TABLE" >&2; exit 1; }
    export KOBALT_NATIVE_EVAL=OFF
    if [[ $variant == eval || $family == qt*-eval || ( $family == android && ${KOBALT_ANDROID_EVAL:-0} == 1 ) ]]; then
        export KOBALT_NATIVE_EVAL=ON
        export KOBUILD_BUILD_ROOT="$root/build/eval-device/native"
    fi
    if [[ $family == android && ${android_id:-} == android-universal ]]; then
        export KOBUILD_BUILD_ROOT="$KOBUILD_BUILD_ROOT/universal"
    fi
    local lock=$family
    if [[ $family == qt* ]]; then
        lock=${family%%-*}
        export KOBALT_NATIVE_KOBO_DIAGNOSTICS=$diagnostics
        export KOBALT_NATIVE_UPDATE_TEST_SERVER=${KOBALT_UPDATE_TEST_SERVER:-OFF}
        if [[ $diagnostics == OFF && $family != *-eval ]]; then
            export KOBUILD_BUILD_ROOT="$root/build/kobuild/release"
        fi
    fi
    if [[ $variant == --check ]]; then lock=tests/$lock; fi
    if [[ $family == qt*-eval && $variant != --check ]]; then
        lock_kobuild_output "$lock" "$root/build/kobo-$family"
    else
        lock_kobuild_output "$lock"
    fi
    if [[ $variant == --check ]]; then
        target=${family%%-*}
        if [[ -z ${KOBUILD_ARM_RUNNER:-}${KOBUILD_ARM_KERNEL:-} ]] && ! command -v qemu-arm >/dev/null; then
            export KOBUILD_ARM_RUNNER="$root/cmake/kobo/run-qemu.sh"
        fi
        bash "$KOBUILD_HOME/kobuild" test "$target"
        return
    fi
    info=$(cmake -P cmake/source-info.cmake)
    read -r commit modified version <<< "$info"
    number=$(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake)
    case $family in
        qt5*|qt6*)
            target=${family%%-*}
            id=kobo-$target
            local archive=$3
            package="$target/$archive"
            cmake -DMODE=begin "-DRUN=kobo:$family" "-DDIAGNOSTICS=$diagnostics" -P cmake/validation-record.cmake || true
            build_kobuild_kobo_package "$target" "$archive"
            ;;
        android)
            id=$android_id
            variant=debug
            package=android/android-build/build/outputs/apk/debug/android-build-debug.apk
            bash "$KOBUILD_HOME/kobuild" build android
            ;;
        kindle|pocketbook)
            id=$family-universal
            package="$family/Kobalt-$family-universal.zip"
            if [[ $family == kindle ]]; then target=kindle-softfp; else target=pocketbook-armhf; fi
            bash "$KOBUILD_HOME/kobuild" build "$family"
            bash "$KOBUILD_HOME/kobuild" build "$target"
            if [[ $variant != eval ]]; then
                bash "$KOBUILD_HOME/kobuild" archive "$family"
            fi
            ;;
        *) echo "Unsupported native package: $family" >&2; exit 2 ;;
    esac
    [[ $(cmake -P cmake/source-info.cmake) == "$info" ]] || { echo 'Source revision changed during build' >&2; exit 1; }
    if [[ $family == qt* ]]; then
        if [[ $variant == eval ]]; then
            local output="$root/build/kobo-$family"
            touch "$output/.native-package"
            cmake -E copy_if_different "$KOBUILD_BUILD_ROOT/$package" "$output"
        fi
        cmake -DMODE=record "-DRUN=kobo:$family" "-DDIAGNOSTICS=$diagnostics" -P cmake/validation-record.cmake || true
    fi
    if [[ $variant == eval && ( $family == kindle || $family == pocketbook ) ]]; then
        # The SDK only archives release builds. Use the same evaluation checks
        # and output locks as the container builds for both installed ABIs.
        local output="$root/build/eval-device/$family" runtime="$KOBUILD_BUILD_ROOT/$family"
        touch "$runtime/package/device-eval" "$KOBUILD_BUILD_ROOT/$target/package/device-eval"
        if [[ $family == kindle ]]; then
            cmake -DEVAL=ON -DBUILD="$output" -DRUNTIME_BUILD="$runtime" -P cmake/kindle/archive.cmake
        else
            cmake -DEVAL=ON -DSOFTFP="$runtime/package" -DARMHF="$KOBUILD_BUILD_ROOT/$target/package" \
                -DOUTPUT="$output/Kobalt-pocketbook-eval.zip" -P cmake/pocketbook/universal.cmake
        fi
        return
    fi
    if [[ $family == android && ${KOBALT_ANDROID_EVAL:-0} == 1 ]]; then
        copy_android_eval "$KOBUILD_BUILD_ROOT/$package"
        return
    fi
    cmake -P cmake/export-package.cmake "$root" "$KOBUILD_BUILD_ROOT/$package" "$id" "$number" "$variant" "$commit" "$modified"
}
