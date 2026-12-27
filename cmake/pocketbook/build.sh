#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
source "$root/cmake/kobuild.sh"
if [[ $# == 0 || ( $# == 1 && $1 == eval && -z ${KOBALT_READER_TRIAL_CA:-} ) ]] && use_kobuild pocketbook; then
    source "$root/cmake/build-container.sh"
    load_build_config "$root" KOBALT_READER_UPDATE_URL
    build_kobuild pocketbook "${1:-release}"
    exit 0
fi
if [[ -n ${KOBALT_READER_TRIAL_CA:-} ]]; then
    echo 'Reader trials require the native PocketBook build without arguments.' >&2
    exit 2
fi
info=$(cmake -P "$root/cmake/source-info.cmake")
read -r KOBALT_SOURCE_COMMIT KOBALT_SOURCE_MODIFIED KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_SOURCE_COMMIT KOBALT_SOURCE_MODIFIED KOBALT_RESOLVED_VERSION
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/cmake/source-info.cmake")
export KOBALT_BUILD_NUMBER
if [[ $# == 1 && $1 == eval ]]; then
    exec cmake -DBUILD_RUNTIMES=ON -DEVAL=ON -P "$here/universal.cmake"
fi
if [[ $# == 1 ]]; then exec bash "$here/build-runtime.sh" "$1"; fi
[[ $# == 0 ]] || exit 2
exec cmake -DBUILD_RUNTIMES=ON -P "$here/universal.cmake"
