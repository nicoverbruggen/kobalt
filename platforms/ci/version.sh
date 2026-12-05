#!/bin/bash
# Use the same version as local builds and the runtime manifest.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
exec "${CMAKE_COMMAND:-cmake}" -DPRINT_VERSION=ON -P "$root/platforms/source-info.cmake"
