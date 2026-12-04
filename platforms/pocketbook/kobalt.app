#!/bin/sh
# PocketBook can start this launcher from Applications or through Open with.
root=/mnt/ext1/applications/kobalt
export QT_QPA_PLATFORM=pocketbook
export QT_PLUGIN_PATH="$root/plugins"
export LD_LIBRARY_PATH="$root/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
case "$0" in
    */system/bin/kobalt.app) export KOBALT_POCKETBOOK_BOOK_LAUNCH=1 ;;
esac
exec "$root/bin/kobalt" "$@"
