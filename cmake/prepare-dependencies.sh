#!/usr/bin/env bash
# Set up the pinned native SDK by default. Pull the legacy images only on request.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if [[ $# == 0 || ( $# == 1 && ( $1 == --native || $1 == --native-android ) ) ]]; then
    source "$root/cmake/kobuild.sh"
    prepare_kobuild "${1:-}"
    exit 0
fi
[[ $# == 1 && $1 == --container ]] || { echo 'Usage: bash platforms/prepare-dependencies.sh [--native|--native-android|--container]' >&2; exit 2; }
engine=${CONTAINER_ENGINE:-docker}
for tool in "$engine" cmake; do
    command -v "$tool" >/dev/null || { echo "Missing required command: $tool" >&2; exit 1; }
done
targets=(qt5 qt6 android linux kindle kindle-softfp pocketbook pocketbook-armhf)
for i in "${!targets[@]}"; do
    target=${targets[i]}
    printf '[%d/%d] %s SDK\n' "$((i + 1))" "${#targets[@]}" "$target"
    image=$(sh "$root/cmake/sdk-image.sh" "$target")
    case "$target" in
        kindle|kindle-softfp|pocketbook|pocketbook-armhf) "$engine" pull --platform linux/amd64 "$image" ;;
        *) "$engine" pull "$image" ;;
    esac
done
exec cmake -P "$root/dependencies/prepare-archives.cmake"
