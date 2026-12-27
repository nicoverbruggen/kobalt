# Both the launcher and the supervisor select under the same launch lock.
# The installed reader always owns the journal, even after several updates.
preflight()
{
    [ -x "$runtime/bin/kobalt" ] || { echo 'Kobalt executable is missing.' >&2; exit 1; }
    [ -x "$runtime/bin/kobalt-device-info" ] || { echo 'Kindle device check is missing.' >&2; exit 1; }
    [ -x "$runtime/bin/kobalt-power-bridge" ] || { echo 'Kindle power bridge is missing.' >&2; exit 1; }
    # Limit the bundled library search path to the packaged binaries.
    if ! LD_LIBRARY_PATH="$runtime/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$loader" --list "$runtime/bin/kobalt" >/dev/null; then
        echo 'The Kindle runtime cannot load Kobalt.' >&2
        exit 1
    fi
    LD_LIBRARY_PATH="$runtime/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$runtime/bin/kobalt-device-info" --preflight "$KOBALT_KINDLE_DISPLAY_PROFILE" || exit 1
}

select_runtime()
{
    KOBALT_KINDLE_DEFER_INDEX=0
    for marker in "$APP_DIR/data/.reader-build" "$APP_DIR"/.ota-*; do
        [ -e "$marker" ] || continue
        selected=$(LD_LIBRARY_PATH="$runtime/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
            "$runtime/bin/kobalt" --select-kindle-runtime "$APP_DIR") || exit 1
        case "$selected" in
            trial:*) KOBALT_KINDLE_DEFER_INDEX=1; selected=${selected#trial:} ;;
        esac
        case "$selected" in
            "") ;;
            */a|*/b)
                case "${selected%/*}" in ""|*[!0-9]*) exit 1 ;; esac
                runtime="$APP_DIR/.ota-$selected/runtime/${runtime##*/}"
                sh "$APP_DIR/launcher/check-storage.sh" "$runtime" || exit 1
                preflight
                ;;
            *) exit 1 ;;
        esac
        break
    done
}
