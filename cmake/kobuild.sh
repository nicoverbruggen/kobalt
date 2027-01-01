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
    if [[ $1 == kobo && ${KOBALT_UPDATE_TEST_SERVER:-OFF} != OFF ]]; then return 1; fi
    if [[ $mode == auto ]]; then
        [[ -z ${CONTAINER_ENGINE:-} ]] && kobuild_ready || return 1
        case $1 in
            android)
                [[ -z ${KOBALT_ANDROID_IMAGE:-} ]] || return 1
                local android=${ANDROID_HOME:-$HOME/Library/Android/sdk}
                [[ -x ${JAVA_HOME:-$android/jdk/jdk-21.0.12.1+1/Contents/Home}/bin/java &&
                   -x ${QT_HOST_PATH:-$HOME/Qt/6.11.3/macos}/bin/androiddeployqt &&
                   -d ${QT_ANDROID_ARM64_PATH:-${KOBUILD_HOME:-$root/build/reader-sdk}/android/current} &&
                   -f $android/platforms/android-36/android.jar && -d $android/ndk/27.2.12479018 &&
                   -x $android/build-tools/36.0.0/apksigner ]] || return 1 ;;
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
       -f $sdk/host/platform && $(<"$sdk/host/platform") == "$(uname -s)-$(uname -m)" &&
       -s ${KOBALT_FONT_TABLE:-$root/build/kobuild/font-metadata/bundled_font_data.inc} ]]
}

prepare_kobuild() {
    kobuild_environment
    cd "$root"
    cmake -P cmake/install-kobuild.cmake
    # Prefer the same Qt as the desktop build over an unrelated system Qt.
    local host qt
    case $(uname -s) in Darwin) host=mac ;; Linux) host=linux ;; esac
    if [[ -z ${CMAKE_PREFIX_PATH:-} && -f build/desktop-$host/CMakeCache.txt ]]; then
        qt=$(sed -n 's/^Qt6_DIR:PATH=//p' "build/desktop-$host/CMakeCache.txt")
        if [[ -n $qt ]]; then export CMAKE_PREFIX_PATH="$qt/../../.."; fi
    fi
    bash "$KOBUILD_HOME/kobuild" prepare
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
    export KOBALT_FONT_TABLE="${KOBALT_FONT_TABLE:-$KOBUILD_BUILD_ROOT/font-metadata/bundled_font_data.inc}"
    export KOBALT_NATIVE_EVAL=OFF
    if [[ $variant == eval || ( $family == android && ${KOBALT_ANDROID_EVAL:-0} == 1 ) ]]; then
        export KOBALT_NATIVE_EVAL=ON
        export KOBUILD_BUILD_ROOT="$root/build/eval-device/native"
    fi
    if [[ $family == android && ${android_id:-} == android-universal ]]; then
        export KOBUILD_BUILD_ROOT="$KOBUILD_BUILD_ROOT/universal"
    fi
    local lock=$family
    if [[ $family == qt* ]]; then lock=${family%%-*}; fi
    if [[ $variant == --check ]]; then lock=tests/$lock; fi
    if [[ $family == qt* && $variant == release ]]; then
        export KOBUILD_BUILD_ROOT="$root/build/kobuild/release"
    fi
    if [[ $family == qt*-eval ]]; then
        lock_kobuild_output "$lock" "$root/build/kobo-$family"
    else
        lock_kobuild_output "$lock"
    fi
    if [[ $variant == --check ]]; then
        bash "$KOBUILD_HOME/kobuild" test "$family"
        return
    fi
    info=$(cmake -P cmake/source-info.cmake)
    read -r commit modified version <<< "$info"
    number=$(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake)
    case $family in
        qt5*|qt6*)
            target=${family%%-*}
            id=kobo-$target
            export KOBALT_NATIVE_KOBO_DIAGNOSTICS=$diagnostics
            local archive=$3
            package="$target/$archive"
            cmake -DMODE=begin "-DRUN=kobo:$family" "-DDIAGNOSTICS=$diagnostics" -P cmake/validation-record.cmake || true
            (
                # Both SDK checks open the diagnostic filename. Point them at
                # this build's ZIP only for the duration of their checks.
                local alias="$KOBUILD_BUILD_ROOT/$target/Kobalt-nickel-$target-diagnostic.zip"
                if [[ $variant == eval || $variant == release ]]; then
                    mkdir -p "$KOBUILD_BUILD_ROOT/$target"
                    if [[ ! -L $alias || $(readlink "$alias") != "$archive" ]]; then
                        ln -s "$archive" "$alias"
                    fi
                    trap 'rm -f "$alias"' EXIT
                fi
                bash "$KOBUILD_HOME/kobuild" build "$target"
            )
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
