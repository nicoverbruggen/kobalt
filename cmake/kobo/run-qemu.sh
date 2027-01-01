#!/bin/bash
# kobuild compiled the tests on the host. Only run the ARM emulator here.
set -euo pipefail
target=${KOBUILD_TEST_OUT##*/}
[[ $target == qt5 || $target == qt6 ]] || exit 2
image=$(sh "$KOBUILD_TEST_SOURCE/cmake/sdk-image.sh" "$target")
exec "${CONTAINER_ENGINE:-docker}" run --init --rm --network=none --cpus=1 --pull=never \
    --user "$(id -u):$(id -g)" -e HOME=/tmp -e KOBUILD_TEST_OUT -e KOBUILD_TEST_SOURCE \
    -e KOBALT_STRICT_MAIN_THREAD -e QT_PLUGIN_PATH -e QT_QPA_PLATFORM -e QT_QPA_FONTDIR \
    --volume "$KOBUILD_TEST_SOURCE:$KOBUILD_TEST_SOURCE:ro" --volume "$KOBUILD_HOME:$KOBUILD_HOME:ro" \
    --workdir "$PWD" "$image" bash "$KOBUILD_HOME/current/bin/kobo-test" "$@"
