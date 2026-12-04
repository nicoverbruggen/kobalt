#!/bin/sh
# Immutable prepared SDK images used by local builds and CI.
# Recipes and upstream source pins: https://github.com/nicoverbruggen/kobuild
# Release: v0.7.0 (ffc0f7b).
set -eu
case "${1:-}" in
    qt5) echo ghcr.io/nicoverbruggen/kobuild@sha256:27861f48f6fb92e106f2cd0d5b99a1a9d893b9bb95f391fc8940bbb7f6b55317 ;;
    qt6) echo ghcr.io/nicoverbruggen/kobuild@sha256:0e9ff2d3afe09f963031204e53184bcafeeac5e0a47deb157b192db1438d557c ;;
    android) echo ghcr.io/nicoverbruggen/kobuild@sha256:d42aac6284da20c197d8ebcd9e17629e6e47842e5d00279523e3abb91cc95d5e ;;
    linux) echo ghcr.io/nicoverbruggen/kobuild@sha256:c08fdbb1a2bdb2878f32b1f985061ad2cb6bc9334872dda10296cb733f8834fe ;;
    kindle) echo ghcr.io/nicoverbruggen/kobuild@sha256:58a7e2d54140e69d58a114d1324fe3a26a74ca57d6f85220a09316bb1d83ac28 ;;
    kindle-softfp) echo ghcr.io/nicoverbruggen/kobuild@sha256:85ede67cbf031cce4d4136686e6cc58da0f18cf1574398a81508fd6097fde3f7 ;;
    *) echo 'Expected qt5, qt6, android, linux, kindle or kindle-softfp' >&2; exit 2 ;;
esac
