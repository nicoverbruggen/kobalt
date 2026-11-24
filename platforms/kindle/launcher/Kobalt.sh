#!/bin/sh
# Name: Kobalt
# Icon: /mnt/us/kobalt/launcher/kobalt-cover.png

launcher=/mnt/us/kobalt/launcher/launch.sh
if [ ! -r "$launcher" ]; then
    echo 'Kobalt is missing. Copy the kobalt folder to the root of Kindle USB storage.' >&2
    exit 1
fi
export KOBALT_KINDLE_SCRIPTLET=1
exec /bin/sh "$launcher" >/dev/null
