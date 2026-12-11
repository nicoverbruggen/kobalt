#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 0 ]]; then echo 'Usage: bash platforms/pocketbook/build.sh' >&2; exit 2; fi
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
info=$(cmake -P "$root/platforms/source-info.cmake")
read -r KOBALT_SOURCE_COMMIT KOBALT_SOURCE_MODIFIED KOBALT_RESOLVED_VERSION <<< "$info"
export KOBALT_SOURCE_COMMIT KOBALT_SOURCE_MODIFIED KOBALT_RESOLVED_VERSION
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/platforms/source-info.cmake")
export KOBALT_BUILD_NUMBER
exec cmake -DBUILD_RUNTIMES=ON -P "$here/universal.cmake"
