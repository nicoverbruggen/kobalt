#!/bin/bash
set -euo pipefail
unsigned=0
export KOBALT_ANDROID_EVAL=0
if [[ $# == 1 && $1 == --unsigned && ${CI:-} == true && ${KOBALT_ANDROID_RELEASE:-0} == 1 ]]; then
    unsigned=1
elif [[ $# == 1 && $1 == eval && ${KOBALT_ANDROID_RELEASE:-0} == 0 ]]; then
    export KOBALT_ANDROID_EVAL=1
elif [[ $# != 0 ]]; then
    echo "Usage: bash cmake/android/build.sh [eval | --unsigned (release CI only)]" >&2; exit 2
fi
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/cmake/build-container.sh"
jobs=${JOBS:-2}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "JOBS must be positive" >&2; exit 2; }
release=${KOBALT_ANDROID_RELEASE:-0}
[[ "$release" == 0 || "$release" == 1 ]] || { echo 'KOBALT_ANDROID_RELEASE must be 0 or 1' >&2; exit 2; }
source "$root/cmake/kobuild.sh"
android_id=android-arm64
if [[ $release == 1 || -n ${QT_ANDROID_ARMV7_PATH:-} ]]; then
    require_android_armv7
    android_id=android-universal
fi
if [[ $release == 1 ]]; then
    load_build_config "$root" KOBALT_ANDROID_UPDATE_API_URL ON
else
    load_build_config "$root"
fi
# Both build backends keep the evaluation APK out of the normal package export.
copy_android_eval() {
    local output="$root/build/eval-device/android"
    mkdir -p "$output"
    cp "$1" "$output/Kobalt-android-eval.apk"
}

if [[ $release == 0 ]] && use_kobuild android; then
    build_kobuild android
    exit 0
fi
# Prepared multi-architecture Android SDK; application dependencies build locally.
image=${KOBALT_ANDROID_IMAGE:-$(sh "$root/cmake/sdk-image.sh" android)}
engine=${CONTAINER_ENGINE:-docker}
read -r arch sdk_id < <("$engine" image inspect "$image" --format '{{.Architecture}} {{.Id}}')
if [[ $android_id == android-universal ]]; then
    arch=universal-$arch
    build_options+=(--volume "$QT_ANDROID_ARMV7_PATH:/qt-armv7:ro" -e QT_ANDROID_ARMV7_PATH=/qt-armv7
        -e CMAKE_BUILD_PARALLEL_LEVEL="$jobs")
fi
if [[ $KOBALT_ANDROID_EVAL == 1 ]]; then arch=eval-$arch; fi
mkdir -p "$root/build/android-$arch" "$root/build/gradle"
info=$(cmake -P "$root/cmake/source-info.cmake")
# The shared dependency cache is created on the host, so the host user owns it.
# Containers mount it at one fixed path, the path stored in its CMake files.
cache=$(cmake -P "$root/dependencies/cache.cmake")
mkdir -p "$cache"
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/cmake/source-info.cmake")
export KOBALT_BUILD_NUMBER
read -r commit modified KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_RESOLVED_VERSION
extra=(-e KOBALT_UNSIGNED="$unsigned")
if [[ "$release" == 1 && $unsigned == 0 ]]; then
    for name in KOBALT_ANDROID_KEYSTORE KOBALT_ANDROID_KEY_ALIAS KOBALT_ANDROID_KEYSTORE_PASSWORD KOBALT_ANDROID_KEY_PASSWORD KOBALT_ANDROID_CERT_SHA256; do
        [[ -n ${!name:-} ]] || { echo "Missing $name" >&2; exit 2; }
    done
    [[ -f $KOBALT_ANDROID_KEYSTORE ]] || { echo 'Release keystore is missing' >&2; exit 2; }
    extra+=(--volume "$KOBALT_ANDROID_KEYSTORE:/signing/release.keystore:ro"
        -e KOBALT_ANDROID_KEYSTORE=/signing/release.keystore -e KOBALT_ANDROID_KEY_ALIAS
        -e KOBALT_ANDROID_KEYSTORE_PASSWORD -e KOBALT_ANDROID_KEY_PASSWORD -e KOBALT_ANDROID_CERT_SHA256)
fi
prepare_font_metadata
own_build_container "$root/build/android-run.XXXXXX"
export_mode=
if [[ $KOBALT_ANDROID_EVAL == 1 ]]; then
    export_mode=eval
elif [[ -z "${CI:-}" && -e "$root/.git" ]]; then export_mode=export; fi
"$engine" run "${build_options[@]}" --cidfile "$container_run_dir/container.cid" -e "KOBALT_EXPORT_SNAPSHOT=/work/build/${container_run_dir##*/}/package" --user "$(id -u):$(id -g)" \
    "${extra[@]}" -e KOBALT_ANDROID_EVAL -e KOBALT_RESOLVED_VERSION -e KOBALT_ANDROID_RELEASE="$release" \
    -e KOBALT_ANDROID_UPDATE_API_URL -e KOBALT_BUILD_NUMBER -e KOBALT_CONTAINER_BUILD_ORIGIN \
    -e HOME=/tmp -e GRADLE_USER_HOME=/gradle -e ANDROID_USER_HOME="/work/build/android-$arch/user-home" -e KOBALT_ANDROID_HOST_ARCH="$arch" \
    --volume "$root:/work" \
    --volume "$root/build/gradle:/gradle" \
    --volume "$cache:/dependency-cache" \
    --workdir /work "$image" bash -euc '
        exec 9>"/work/build/android-$KOBALT_ANDROID_HOST_ARCH/build.lock"
        flock -n 9 || { echo "Android output is in use by another build" >&2; exit 1; }
        cmake -DOUTPUT="/work/build/android-$KOBALT_ANDROID_HOST_ARCH/user-folders-tests" -P /work/cmake/android/check-user-folders.cmake
        started=$SECONDS
        options=(-DKOBALT_ANDROID_RELEASE=OFF)
        if [[ $KOBALT_ANDROID_RELEASE == 1 ]]; then options=(-DKOBALT_ANDROID_RELEASE=ON -DCMAKE_BUILD_TYPE=Release); fi
        cmake --preset android "${options[@]}" -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" \
            -DKOBALT_SDK_ID="$4" -DKOBALT_DEPENDENCY_JOBS="$1" -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_COMMIT="$2" -DKOBALT_COMMIT_MODIFIED="$3"
        echo "Configure: $((SECONDS - started)) seconds"
        started=$SECONDS
        cmake --build --preset android --parallel "$1"
        test_variant=Debug
        if [[ $KOBALT_ANDROID_RELEASE == 1 ]]; then test_variant=Release; fi
        (cd "/work/build/android-$KOBALT_ANDROID_HOST_ARCH/android-build" && ./gradlew "test${test_variant}UnitTest" --no-daemon)
        if [[ $KOBALT_ANDROID_RELEASE == 1 ]]; then
            apk="/work/build/android-$KOBALT_ANDROID_HOST_ARCH/android-build/build/outputs/apk/release/android-build-release-unsigned.apk"
            [[ -f $apk ]] || { echo "Missing unsigned release APK: $apk" >&2; exit 1; }
            if [[ -n ${QT_ANDROID_ARMV7_PATH:-} ]]; then
                # Both libraries can be packaged even when Qt only loads them on ARM64.
                resources=$("$ANDROID_HOME/build-tools/$KOBUILD_ANDROID_BUILD_TOOLS/aapt" dump --values resources "$apk")
                for abi in arm64-v8a armeabi-v7a; do
                    for lib in crypto_3 ssl_3; do
                        [[ $resources == *"\"$abi;$lib\""* ]] || { echo "Missing Qt preload: $abi;$lib" >&2; exit 1; }
                    done
                done
            fi
            if [[ $KOBALT_UNSIGNED == 1 ]]; then cp "$apk" /work/build/unsigned.apk; exit 0; fi
            signed="/work/build/android-$KOBALT_ANDROID_HOST_ARCH/Kobalt-android-universal.apk"
            bash /work/cmake/android/sign-apk.sh "$apk" "$signed"
            apk=$signed
        else
            apk="/work/build/android-$KOBALT_ANDROID_HOST_ARCH/android-build/build/outputs/apk/debug/android-build-debug.apk"
        fi
        if [[ -n $5 ]]; then cp "$apk" "$KOBALT_EXPORT_SNAPSHOT"; fi
        echo "Build and APK: $((SECONDS - started)) seconds"
    ' kobalt-android "$jobs" "$commit" "$modified" "$sdk_id" "$export_mode"
if [[ $export_mode == eval ]]; then
    copy_android_eval "$container_run_dir/package"
elif [[ "$export_mode" == export ]]; then
    variant=debug
    [[ "$release" == 0 ]] || variant=release
    cmake -P "$root/cmake/export-package.cmake" "$root" "$container_run_dir/package" "$android_id" \
        "$KOBALT_BUILD_NUMBER" "$variant" "$commit" "$modified"
fi
