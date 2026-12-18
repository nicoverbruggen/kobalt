#!/bin/bash
# Only run on the disposable Linux CI builder, after linker benchmarks.
set -euo pipefail
cd build
find desktop-linux -maxdepth 1 -type f -executable -name 'kobalt-*' -exec strip --strip-debug {} +
tar --exclude=CMakeFiles --exclude=.ninja_deps --exclude=.ninja_log --exclude='*.a' -cf - desktop-linux
