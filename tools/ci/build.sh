#!/bin/bash
# Build one public release target. Publication is owned by the workflow.
set -euo pipefail
case "$#:${1-}:${2-}" in
    1:qt5:|1:qt6:|1:android:|1:kindle:|1:pocketbook:) mode=full ;;
    2:android:--assemble) mode=assemble ;;
    2:android:--unsigned) mode=unsigned ;;
    *) echo 'Invalid release target or build phase' >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
version=$(bash tools/ci/version.sh)
number=$(cmake -DPRINT_BUILD_NUMBER=ON -P cmake/source-info.cmake)
export KOBALT_RELEASE_VERSION=$version
export JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
echo "CI compiler jobs: $JOBS"
image=$(sh cmake/sdk-image.sh "$1")
case "$1" in
    kindle|pocketbook) docker pull --platform linux/amd64 "$image" ;;
    qt5|qt6|android) docker pull "$image" ;;
    *) echo "Unknown release target: $1" >&2; exit 2 ;;
esac
mkdir -p build/release
softfp_image=
armhf_image=
if [[ $1 == android ]]; then
    export KOBALT_ANDROID_RELEASE=1
    if [[ $mode == unsigned ]]; then
        exec bash cmake/android/build.sh --unsigned
    elif [[ $mode == assemble ]]; then
        unsigned=build/unsigned.apk
        package=build/Kobalt-android-arm64.apk
        docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp --volume "$root:/work" --workdir /work \
            --volume "${KOBALT_ANDROID_KEYSTORE:?}:/signing/release.keystore:ro" \
            -e KOBALT_ANDROID_KEYSTORE=/signing/release.keystore -e KOBALT_ANDROID_KEY_ALIAS \
            -e KOBALT_ANDROID_KEYSTORE_PASSWORD -e KOBALT_ANDROID_KEY_PASSWORD -e KOBALT_ANDROID_CERT_SHA256 \
            "$image" bash cmake/android/sign-apk.sh "$unsigned" "$package"
    else
        bash cmake/android/build.sh
        arch=$(docker image inspect "$image" --format '{{.Architecture}}')
        unsigned="build/android-$arch/android-build/build/outputs/apk/release/android-build-release-unsigned.apk"
        package="build/android-$arch/Kobalt-android-arm64.apk"
    fi
    bash cmake/android/check-notices.sh "$package"
    docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp --volume "$root:/work" --workdir /work "$image" \
        bash cmake/android/test-signing.sh "$unsigned"
    cp "$package" "$package.signing.txt" build/release/
elif [[ $1 == kindle ]]; then
    softfp_image=$(sh cmake/sdk-image.sh kindle-softfp)
    docker pull --platform linux/amd64 "$softfp_image"
    bash cmake/kindle/build.sh
    package=build/kindle/Kobalt-kindle-universal.zip
    (cd build/kindle && shasum -a 256 -c Kobalt-kindle-universal.zip.sha256)
    cp "$package" "$package.sha256" build/release/
elif [[ $1 == pocketbook ]]; then
    armhf_image=$(sh cmake/sdk-image.sh pocketbook-armhf)
    export KOBALT_POCKETBOOK_SDK_IMAGE="$image" KOBALT_POCKETBOOK_ARMHF_SDK_IMAGE="$armhf_image"
    docker pull --platform linux/amd64 "$armhf_image"
    bash cmake/pocketbook/build.sh
    package=build/pocketbook/Kobalt-pocketbook-universal.zip
    cp "$package" build/release/
else
    export KOBALT_DOCKER_CPUS=${KOBALT_DOCKER_CPUS:-$JOBS}
    verbose=$(bash tools/ci/diagnostics.sh "$version")
    # The adapter tests run first, with the package's logging, so the package
    # build reuses their objects.
    KOBALT_VERBOSE_DIAGNOSTICS=$verbose bash cmake/kobo/build.sh "$1" --check
    KOBALT_VERBOSE_DIAGNOSTICS=$verbose bash cmake/kobo/build.sh "$1"
    suffix=
    [[ $verbose != ON ]] || suffix=-diagnostic
    package="build/kobo-$1/Kobalt-nickel-$1$suffix.zip"
    cp "$package" "build/release/Kobalt-$1.zip"
fi
jq -n --arg version "$version" --argjson number "$number" --arg target "$1" --arg commit "$(git rev-parse HEAD)" \
    --arg sdk "$image" --arg softfp "$softfp_image" --arg armhf "$armhf_image" --arg sha "$(shasum -a 256 "$package" | awk '{print $1}')" \
    '{version:$version,buildNumber:$number,target:$target,commit:$commit,sdk:$sdk,sha256:$sha} + (if $softfp == "" then {} else {softfpSdk:$softfp} end) + (if $armhf == "" then {} else {armhfSdk:$armhf} end)' > "build/release/build-$1.json"
