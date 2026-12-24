#!/usr/bin/env bash
set -euo pipefail
variant=
if [[ $# == 1 && $1 == eval ]]; then
    variant=eval-device/
elif [[ $# != 0 ]]; then
    echo 'Usage: bash cmake/kindle/build.sh [eval]' >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
source "$root/cmake/kobuild.sh"
if [[ -z $variant ]] && use_kobuild kindle; then
    source "$root/cmake/build-container.sh"
    load_build_config "$root"
    build_kobuild kindle
    exit 0
fi
exec cmake -DBUILD="$here/../../build/${variant}kindle" -DEVAL="${variant:+ON}" -DBUILD_RUNTIMES=ON -P "$here/archive.cmake"
