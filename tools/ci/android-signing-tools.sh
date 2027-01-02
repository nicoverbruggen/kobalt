#!/bin/bash
# Compare the runner's Build Tools to the ones that produced the unsigned APK.
set -euo pipefail
cd "${ANDROID_HOME:?}/build-tools/${KOBUILD_ANDROID_BUILD_TOOLS:?}"
[[ -x apksigner && -x zipalign ]] || exit 1
digest=$(sha256sum apksigner lib/apksigner.jar zipalign lib64/libc++.so | sha256sum)
echo "$KOBUILD_ANDROID_BUILD_TOOLS:${digest%% *}"
