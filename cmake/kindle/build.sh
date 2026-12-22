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
exec cmake -DBUILD="$here/../../build/${variant}kindle" -DEVAL="${variant:+ON}" -DBUILD_RUNTIMES=ON -P "$here/archive.cmake"
