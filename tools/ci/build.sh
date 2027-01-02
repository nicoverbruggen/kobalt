#!/bin/bash
# Build one public release target. Publication is owned by the workflow.
set -euo pipefail
case "$#:${1-}:${2-}" in
    1:qt5:|1:qt6:|1:android:|1:kindle:|1:pocketbook:) mode=full ;;
    2:kindle:--assemble|2:pocketbook:--assemble|2:android:--assemble) mode=assemble ;;
    2:kindle:--runtime|2:kindle-softfp:--runtime|2:pocketbook:--runtime|2:pocketbook-armhf:--runtime) mode=runtime ;;
    2:android:--unsigned) mode=unsigned ;;
    *) echo 'Invalid release target or build phase' >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
source cmake/kobuild.sh
if [[ $1 == android ]]; then
    if [[ $mode == assemble ]]; then
        bash cmake/android/check-notices.sh build/unsigned.apk --universal
    else
        require_android_armv7
    fi
fi
version=$(bash tools/ci/version.sh)
number=$(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake)
export KOBALT_RELEASE_VERSION=$version
export JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
echo "CI compiler jobs: $JOBS"
export KOBALT_DOCKER_CPUS=${KOBALT_DOCKER_CPUS:-$JOBS}
case $1 in
    qt*) family=kobo; verbose=$(bash tools/ci/diagnostics.sh "$version") ;;
    *) family=${1%%-*}; verbose=ON ;;
esac
out=build
# The Linux build independently regenerates and checks the committed table.
# Stage it where both the native SDK and the Android container expect it.
if [[ $mode != assemble && -n ${KOBALT_CI_FONT_SHA256+x} ]]; then
    table="$root/build/font-metadata/bundled_font_data.inc"
    mkdir -p "$root/build/font-metadata"
    cp "$root/assets/fonts/bundled_font_data.inc" "$table"
    if [[ ! $KOBALT_CI_FONT_SHA256 =~ ^[0-9a-f]{64}$ || ! -s $table || $(shasum -a 256 "$table" | awk '{print $1}') != "$KOBALT_CI_FONT_SHA256" ]]; then
        echo 'Missing or mismatched CI font table' >&2
        exit 1
    fi
    export KOBALT_FONT_TABLE="$table"
fi
if [[ $family != android ]] && use_kobuild "$family"; then
    export KOBALT_BUILD_BACKEND=native
    image=$(cmake -DPRINT_KOBUILD_ID=ON -P cmake/install-kobuild.cmake)
    out=build/kobuild
    if [[ $mode != assemble ]]; then
        kobuild_environment
        cmake -P cmake/install-kobuild.cmake
        source cmake/build-container.sh
        load_build_config "$root"
        if [[ -z ${KOBALT_FONT_TABLE:-} ]]; then
            prepare_kobuild_fonts
            export KOBALT_FONT_TABLE="$KOBUILD_BUILD_ROOT/font-metadata/bundled_font_data.inc"
        fi
        if [[ ${KOBALT_PLATFORM_CCACHE:-0} == 1 ]]; then
            export CMAKE_C_COMPILER_LAUNCHER="$root/build/ci-bin/ccache"
            export CMAKE_CXX_COMPILER_LAUNCHER="$root/build/ci-bin/ccache"
            export CCACHE_DIR="$root/build/compiler-cache" CCACHE_MAXSIZE=300M CCACHE_COMPILERCHECK=content
        fi
    fi
else
    if [[ $family != android ]]; then export KOBALT_BUILD_BACKEND=container; fi
    if [[ $mode != assemble && -z ${KOBALT_CI_FONT_SHA256:-} ]] &&
        { [[ ${KOBALT_BUILD_BACKEND:-} == container ]] || ! kobuild_ready; }; then
        docker pull "$(sh cmake/sdk-image.sh linux)"
    fi
    image=$(sh cmake/sdk-image.sh "$1")
fi
if [[ $mode == runtime ]]; then
    if [[ $KOBALT_BUILD_BACKEND == native ]]; then
        bash "$KOBUILD_HOME/kobuild" build "$1"
    else
        docker pull --platform linux/amd64 "$image"
        case "$1" in
            kindle*) KOBALT_KINDLE_TARGET="$1" bash cmake/kindle/build-runtime.sh ;;
            pocketbook*) bash cmake/pocketbook/build.sh "$1" ;;
        esac
    fi
    # Tar preserves executable bits and the paths expected by both packagers.
    echo "$image" > "$out/$1/sdk.txt"
    tar --zstd -cf "build/$1.tar.zst" -C "$out" "$1/package" "$1/build_info.h" "$1/sdk.txt"
    exit 0
fi
restore_runtime() {
    mkdir -p "$out"
    tar --zstd -xf "build/$1.tar.zst" -C "$out" "$1/package" "$1/build_info.h" "$1/sdk.txt"
    [[ $(<"$out/$1/sdk.txt") == "$2" ]] || { echo "Wrong SDK for $1" >&2; exit 1; }
    grep -Fq "kobaltBuildNumber = \"$number\"" "$out/$1/build_info.h"
    grep -Fq "kobaltCommit = \"$(git rev-parse --short HEAD)\"" "$out/$1/build_info.h"
}
mkdir -p build/release
softfp_image=
armhf_image=
if [[ $1 == android ]]; then
    runner_signing=false
    if [[ $mode == assemble && ${KOBALT_SIGNING_TOOLS:-} =~ ^[0-9]+[.][0-9]+[.][0-9]+:[0-9a-f]{64}$ &&
          -n ${ANDROID_HOME:-} && -n ${JAVA_HOME_21_X64:-} && -x $JAVA_HOME_21_X64/bin/java &&
          -x $JAVA_HOME_21_X64/bin/keytool ]]; then
        export KOBUILD_ANDROID_BUILD_TOOLS=${KOBALT_SIGNING_TOOLS%%:*}
        if actual=$(bash tools/ci/android-signing-tools.sh) && [[ $actual == "$KOBALT_SIGNING_TOOLS" ]]; then
            export JAVA_HOME="$JAVA_HOME_21_X64" PATH="$JAVA_HOME_21_X64/bin:$PATH"
            runner_signing=true
            echo "Using verified runner Android Build Tools $KOBUILD_ANDROID_BUILD_TOOLS and JDK 21"
        fi
    fi
    if [[ $runner_signing == false ]]; then
        docker pull "$image"
    fi
    export KOBALT_ANDROID_RELEASE=1
    if [[ $mode == unsigned ]]; then
        exec bash cmake/android/build.sh --unsigned
    elif [[ $mode == assemble ]]; then
        unsigned=build/unsigned.apk
        package=build/Kobalt-android-universal.apk
        if [[ $runner_signing == true ]]; then
            bash cmake/android/sign-apk.sh "$unsigned" "$package"
        else
            docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp --volume "$root:/work" --workdir /work \
                --volume "${KOBALT_ANDROID_KEYSTORE:?}:/signing/release.keystore:ro" \
                -e KOBALT_ANDROID_KEYSTORE=/signing/release.keystore -e KOBALT_ANDROID_KEY_ALIAS \
                -e KOBALT_ANDROID_KEYSTORE_PASSWORD -e KOBALT_ANDROID_KEY_PASSWORD -e KOBALT_ANDROID_CERT_SHA256 \
                "$image" bash cmake/android/sign-apk.sh "$unsigned" "$package"
        fi
    else
        bash cmake/android/build.sh
        arch=universal-$(docker image inspect "$image" --format '{{.Architecture}}')
        unsigned="build/android-$arch/android-build/build/outputs/apk/release/android-build-release-unsigned.apk"
        package="build/android-$arch/Kobalt-android-universal.apk"
    fi
    bash cmake/android/check-notices.sh "$package" --universal
    if [[ $runner_signing == true ]]; then
        bash cmake/android/test-signing.sh "$unsigned"
    else
        docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp --volume "$root:/work" --workdir /work "$image" \
            bash cmake/android/test-signing.sh "$unsigned"
    fi
    cp "$package" "$package.signing.txt" build/release/
elif [[ $1 == kindle ]]; then
    softfp_image=$image
    if [[ $KOBALT_BUILD_BACKEND == container ]]; then softfp_image=$(sh cmake/sdk-image.sh kindle-softfp); fi
    if [[ $mode == assemble ]]; then
        restore_runtime kindle "$image"
        restore_runtime kindle-softfp "$softfp_image"
        cmake -DBUILD="$root/$out/kindle" -P cmake/kindle/archive.cmake
    else
        if [[ $KOBALT_BUILD_BACKEND == container ]]; then
            docker pull --platform linux/amd64 "$image"
            docker pull --platform linux/amd64 "$softfp_image"
        fi
        bash cmake/kindle/build.sh
    fi
    package=$out/kindle/Kobalt-kindle-universal.zip
    (cd "$out/kindle" && shasum -a 256 -c Kobalt-kindle-universal.zip.sha256)
    cp "$package" "$package.sha256" build/release/
elif [[ $1 == pocketbook ]]; then
    armhf_image=$image
    if [[ $KOBALT_BUILD_BACKEND == container ]]; then armhf_image=$(sh cmake/sdk-image.sh pocketbook-armhf); fi
    package=$out/pocketbook/Kobalt-pocketbook-universal.zip
    if [[ $mode == assemble ]]; then
        restore_runtime pocketbook "$image"
        restore_runtime pocketbook-armhf "$armhf_image"
        cmake -DSOFTFP="$root/$out/pocketbook/package" -DARMHF="$root/$out/pocketbook-armhf/package" \
            -DOUTPUT="$root/$package" -P cmake/pocketbook/universal.cmake
    else
        if [[ $KOBALT_BUILD_BACKEND == container ]]; then
            export KOBALT_POCKETBOOK_SDK_IMAGE="$image" KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE="$armhf_image"
            docker pull --platform linux/amd64 "$image"
            docker pull --platform linux/amd64 "$armhf_image"
        fi
        bash cmake/pocketbook/build.sh
    fi
    cp "$package" build/release/
else
    suffix=
    [[ $verbose != ON ]] || suffix=-diagnostic
    archive="Kobalt-nickel-$1$suffix.zip"
    if [[ $KOBALT_BUILD_BACKEND == container ]]; then
        docker pull "$image"
        directory=build/kobo-$1
        KOBALT_VERBOSE_DIAGNOSTICS=$verbose bash cmake/kobo/build.sh "$1" --check
        KOBALT_VERBOSE_DIAGNOSTICS=$verbose bash cmake/kobo/build.sh "$1"
    else
        command -v qemu-arm >/dev/null || { echo "Install qemu-user for Kobo adapter tests" >&2; exit 1; }
        load_build_config "$root" KOBALT_UPDATE_API_URL ON
        # kobuild test appends /tests to the build root. Keep the same Ninja
        # tree for packaging so the ZIP uses the objects we just tested.
        export KOBALT_NATIVE_KOBO_DIAGNOSTICS=$verbose
        if [[ $verbose == OFF ]]; then KOBUILD_BUILD_ROOT="$KOBUILD_BUILD_ROOT/release"; fi
        directory=$KOBUILD_BUILD_ROOT/tests/$1
        lock_kobuild_output "tests/$1"
        bash "$KOBUILD_HOME/kobuild" test "$1"
        # A previous archive must not stand in for a missing build output.
        rm -f "$directory/$archive"
        KOBUILD_BUILD_ROOT="$KOBUILD_BUILD_ROOT/tests" build_kobuild_kobo_package "$1" "$archive"
    fi
    package="$directory/$archive"
    cp "$package" "build/release/Kobalt-$1.zip"
fi
jq -n --arg version "$version" --argjson number "$number" --arg target "$1" --arg commit "$(git rev-parse HEAD)" \
    --arg sdk "$image" --arg softfp "$softfp_image" --arg armhf "$armhf_image" --arg sha "$(shasum -a 256 "$package" | awk '{print $1}')" \
    '{version:$version,buildNumber:$number,target:$target,commit:$commit,sdk:$sdk,sha256:$sha} + (if $softfp == "" then {} else {softfpSdk:$softfp} end) + (if $armhf == "" then {} else {armhfSdk:$armhf} end)' > "build/release/build-$1.json"
