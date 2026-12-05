# Sourced by the container build scripts.
load_build_config() {
    local checkout=$1 name=${2:-} required=${3:-OFF} config value
    config=$("${CMAKE_COMMAND:-cmake}" "-DOTA_VARIABLE=$name" "-DOTA_REQUIRED=$required" \
        "-DBUILD_CONFIG_ROOT=$checkout" -P "${BASH_SOURCE[0]%/*}/build-config.cmake") || return
    read -r KOBALT_CONTAINER_BUILD_ORIGIN value <<< "$config"
    export KOBALT_CONTAINER_BUILD_ORIGIN
    if [[ -n "$name" ]]; then
        export "$name=$value"
    fi
}

remove_build_container() {
    local result=$?
    trap - EXIT INT TERM
    if [[ -s "$container_run_dir/container.cid" ]]; then
        if ! "$engine" rm -f "$(cat "$container_run_dir/container.cid")" > /dev/null 2>&1; then
            echo "Cannot remove the build container; its ID is retained in $container_run_dir/container.cid" >&2
            exit 1
        fi
    fi
    rm -rf "$container_run_dir"
    exit "$result"
}

# Keep the container ID until removal succeeds, including on interruption.
own_build_container() {
    container_run_dir=$(mktemp -d "$1")
    trap remove_build_container EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
}
