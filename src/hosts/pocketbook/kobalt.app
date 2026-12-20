#!/bin/sh
# PocketBook can start this launcher from Applications or through Open with.
if [ -r /proc/uptime ] && read -r KOBALT_PB_LAUNCH_UPTIME idle < /proc/uptime; then
    export KOBALT_PB_LAUNCH_UPTIME
fi
root=/mnt/ext1/applications/kobalt
suffix=
# Single-runtime packages keep the reader in bin on both ABIs.
if [ -d "$root/bin-armhf" ]; then
    if [ -x /lib/ld-linux-armhf.so.3 ]; then
        if [ ! -x /lib/ld-linux.so.3 ]; then
            suffix=-armhf
        else
            # Both loaders are installed. Use the one running the firmware shell.
            loader=$(LD_TRACE_LOADED_OBJECTS=1 /bin/sh -c : | awk '
                $1 == "/lib/ld-linux-armhf.so.3" || $1 == "/lib/ld-linux.so.3" { print $1 }
            ')
            case "$loader" in
                /lib/ld-linux-armhf.so.3) suffix=-armhf ;;
                /lib/ld-linux.so.3) ;;
                *) echo "Cannot identify the PocketBook shell ABI." >&2; exit 1 ;;
            esac
        fi
    elif [ ! -x /lib/ld-linux.so.3 ]; then
        echo "Missing PocketBook ARM loader." >&2
        exit 1
    fi
fi
export QT_QPA_PLATFORM=pocketbook
export QT_PLUGIN_PATH="$root/plugins$suffix"
export LD_LIBRARY_PATH="$root/lib$suffix${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
case "$0" in
    */system/bin/kobalt.app) export KOBALT_POCKETBOOK_BOOK_LAUNCH=1 ;;
esac
exec "$root/bin$suffix/kobalt" "$@"
