#!/usr/bin/env bash
# Warm the SDK image store and shared source archive cache before building.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
engine=${CONTAINER_ENGINE:-docker}
for tool in "$engine" cmake; do
    command -v "$tool" >/dev/null || { echo "Missing required command: $tool" >&2; exit 1; }
done
targets=(qt5 qt6 android linux kindle kindle-softfp pocketbook pocketbook-armhf)
for i in "${!targets[@]}"; do
    target=${targets[i]}
    printf '[%d/%d] %s SDK\n' "$((i + 1))" "${#targets[@]}" "$target"
    image=$(sh "$root/platforms/sdk-image.sh" "$target")
    case "$target" in
        kindle|kindle-softfp|pocketbook|pocketbook-armhf) "$engine" pull --platform linux/amd64 "$image" ;;
        *) "$engine" pull "$image" ;;
    esac
done
exec cmake -P "$root/dependencies/prepare-archives.cmake"
