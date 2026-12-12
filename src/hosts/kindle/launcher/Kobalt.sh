#!/bin/sh
# Name: Kobalt
# Icon: /mnt/us/kobalt/launcher/kobalt-cover.png

launcher=/mnt/us/kobalt/launcher/launch.sh
if [ ! -r "$launcher" ]; then
    echo 'Kobalt is missing. Copy the kobalt folder to the root of Kindle USB storage.' >&2
    exit 1
fi
sh /mnt/us/kobalt/launcher/show-loading.sh
export KOBALT_KINDLE_SCRIPTLET=1
# Keep successful preflight diagnostics off the loading screen. Show errors through the scriptlet.
# SH_Integration returns to Home when this script exits. Its detached supervisor
# holds this pipe on fd 3 until the reader closes, even after launch.sh returns.
errors=$(/bin/sh "$launcher" 3>&1 2>&1 >/dev/null) || {
    status=$?
    printf '%s\n' "$errors" >&2
    exit "$status"
}
