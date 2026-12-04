#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 0 ]]; then echo 'Usage: bash platforms/kindle/build.sh' >&2; exit 2; fi
here=$(cd "$(dirname "$0")" && pwd)
exec cmake -DBUILD="$here/../../build/kindle" -DBUILD_RUNTIMES=ON -P "$here/archive.cmake"
