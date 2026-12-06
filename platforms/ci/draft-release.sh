#!/bin/bash
# Tag jobs assemble a draft only after every package and source job succeeds.
set -euo pipefail
version=${KOBALT_RELEASE_VERSION:?}
[[ ${GITHUB_REF:-} == "refs/tags/$version" ]] || { echo 'Draft releases require the matching tag push' >&2; exit 2; }
for name in Kobalt-qt5.zip Kobalt-qt6.zip Kobalt-android-arm64.apk Kobalt-kindle-universal.zip Kobalt-pocketbook-arm32.zip Kobalt-sources.tar.gz; do
    [[ -s build/release/$name ]] || { echo "Missing release artifact: $name" >&2; exit 1; }
done
(cd build/release && shasum -a 256 Kobalt-* build-*.json > SHA256SUMS)
if gh release view "$version" --json isDraft --jq .isDraft > build/release/draft-state.txt 2>build/release/draft-query.log; then
    [[ $(cat build/release/draft-state.txt) == true ]] || { echo 'Refusing to replace a published release' >&2; exit 1; }
else
    # A failed lookup may also be authentication or network failure. Creation
    # checks the tag server-side and must succeed before any upload occurs.
    prerelease=()
    [[ $version != *-* ]] || prerelease=(--prerelease)
    gh release create "$version" --verify-tag --draft "${prerelease[@]}" --title "Kobalt $version" --generate-notes
fi
rm -f build/release/draft-state.txt build/release/draft-query.log
assets=()
for asset in build/release/Kobalt-* build/release/build-*.json build/release/SHA256SUMS; do
    case "${asset##*/}" in
        Kobalt-android-arm64.apk) label='Kobalt for Android';;
        Kobalt-qt5.zip) label='Kobalt for Kobo OS 4';;
        Kobalt-qt6.zip) label='Kobalt for Kobo OS 6';;
        Kobalt-kindle-universal.zip) label='Kobalt for Kindle (experimental)';;
        Kobalt-kindle-universal.zip.sha256) label='Kindle package checksum';;
        Kobalt-pocketbook-arm32.zip) label='Kobalt for PocketBook (experimental)';;
        build-kindle.json) label='Kindle build metadata';;
        build-pocketbook.json) label='PocketBook build metadata';;
        Kobalt-sources.tar.gz) label='Source code and dependencies';;
        Kobalt-android-arm64.apk.signing.txt) label='Android signing report';;
        build-android.json) label='Android build metadata';;
        build-qt5.json) label='Kobo OS 4 build metadata';;
        build-qt6.json) label='Kobo OS 6 build metadata';;
        SHA256SUMS) label='SHA-256 checksums';;
        *) label=;;
    esac
    assets+=("$asset${label:+#$label}")
done
gh release upload "$version" "${assets[@]}" --clobber
