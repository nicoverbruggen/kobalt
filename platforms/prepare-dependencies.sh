#!/usr/bin/env bash
# Keep the workspace setup command usable from any working directory.
set -euo pipefail
exec bash "$(dirname "$0")/../cmake/prepare-dependencies.sh" "$@"
