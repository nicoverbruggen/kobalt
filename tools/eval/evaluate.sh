#!/usr/bin/env bash
# Called by start.sh from the repository root.
set -euo pipefail

usage() {
    cat <<'HELP'
Usage: ./start.sh evaluate --base REV [--target REV] [--profile quick|complete|release]
                           [--qt-prefix DIR] [--jobs N] [--prepare-only]
                           [--fixture-bundle PATH_OR_URL --fixture-sha256 HEX]
                           [--device-pair DIR | --device-runner PROGRAM --device-target qt5|qt6]
       ./start.sh evaluate --resume ID [--prepare-only [--jobs N]]

Target defaults to HEAD. Complete is the default profile. Quick runs a smaller
desktop check. Release requires evidence from a physical reader.
--jobs N sets desktop build, test and gallery workers during preparation.
--prepare-only stops before timed desktop runs. Resume using the printed ID.
--resume ID --prepare-only restarts interrupted complete-profile sanitizer checks.
See doc/release-evaluation.md for device setup and the evidence format.
HELP
}

options=()
while (($#)); do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --prepare-only) options+=(-DPREPARE_ONLY=ON); shift; continue ;;
        --base) key=BASE ;;
        --target) key=TARGET ;;
        --profile) key=PROFILE ;;
        --qt-prefix) key=QT_PREFIX ;;
        --resume) key=RESUME ;;
        --jobs) key=JOBS ;;
        --device-pair) key=DEVICE_PAIR ;;
        --device-runner) key=DEVICE_RUNNER ;;
        --fixture-bundle) key=FIXTURE_BUNDLE ;;
        --fixture-sha256) key=FIXTURE_SHA256 ;;
        --device-target) key=DEVICE_TARGET ;;
        *) usage >&2; exit 2 ;;
    esac
    if [[ -z ${2:-} || $2 == -* || $2 == *';'* || $2 == *$'\n'* ]]; then
        echo "Expected a value for $1" >&2
        exit 2
    fi
    if [[ $key == JOBS && ! $2 =~ ^[1-9][0-9]*$ ]]; then
        echo "--jobs requires a positive integer" >&2
        exit 2
    fi
    options+=("-D$key=$2")
    shift 2
done
if (("${#options[@]}" == 0)); then usage >&2; exit 2; fi
exec cmake "${options[@]}" -P tools/eval/workflow.cmake
