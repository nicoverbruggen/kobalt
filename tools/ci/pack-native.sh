#!/bin/bash
# Only run on the disposable Linux CI builder, after linker benchmarks.
set -euo pipefail
cd build
tar --exclude=CMakeFiles --exclude=.ninja_deps --exclude=.ninja_log --exclude='*.a' -cf - desktop-linux
