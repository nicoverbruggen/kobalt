#!/bin/bash
# Keep the audited Android runtime and its notices tied to the prepared SDK.
set -euo pipefail
[[ $# == 1 || ( $# == 2 && $2 == --universal ) ]] || { echo 'Expected APK [--universal]' >&2; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
manifest="$root/dependencies/android-runtime.json"
[[ $(sh "$root/cmake/sdk-image.sh" android) == $(jq -r .sdk_image "$manifest") ]] || {
    echo 'Android SDK changed: review runtime notices and source pins' >&2; exit 1;
}
while IFS=$'\t' read -r name expected; do
    actual=$(shasum -a 256 "$root/assets/notices/$name" | awk '{print $1}')
    [[ $actual == "$expected" ]] || { echo "Notice checksum mismatch: $name" >&2; exit 1; }
done < <(jq -r '.notices | to_entries[] | [.key,.value] | @tsv' "$manifest")
for module in qtbase qtsensors; do
    revision=$(jq -r ".${module}_revision" "$manifest")
    [[ $(jq -r --arg name "$module-android" '.[$name].url' "$root/dependencies/release-sources.json") == "https://codeload.github.com/qt/$module/tar.gz/$revision" ]] || {
        echo "Qt source pin mismatch: $module" >&2; exit 1;
    }
done
actual=$(unzip -Z1 "$1" | sed -n '/^lib\/.*\.so$/p' | LC_ALL=C sort)
abis=(arm64-v8a)
if [[ ${2:-} == --universal ]]; then abis+=(armeabi-v7a); fi
expected=$(for abi in "${abis[@]}"; do
    jq -r --arg abi "$abi" '.native_libraries[] | "lib/\($abi)/" + sub("arm64-v8a"; $abi)' "$manifest"
done | LC_ALL=C sort)
[[ $actual == "$expected" ]] || { echo 'APK runtime changed: review notices and source inputs' >&2; exit 1; }
echo 'PASS: Android runtime inventory, notices and Qt source pins'
