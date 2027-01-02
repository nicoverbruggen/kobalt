# Sourced by the container build scripts.
# Both Android ABIs share one cache in the universal APK job. Keep the
# compiler and the cache inside the existing checkout mount.
build_options=(--pull=never)
if [[ ${KOBALT_PLATFORM_CCACHE:-0} == 1 ]]; then
    cache_size=300M
    if [[ ${KOBALT_ANDROID_RELEASE:-0} == 1 ]]; then cache_size=${CCACHE_MAXSIZE:-$cache_size}; fi
    build_options+=(-e CMAKE_C_COMPILER_LAUNCHER=/work/build/ci-bin/ccache
        -e CMAKE_CXX_COMPILER_LAUNCHER=/work/build/ci-bin/ccache
        -e CCACHE_DIR=/work/build/compiler-cache -e "CCACHE_MAXSIZE=$cache_size"
        -e CCACHE_COMPILERCHECK=content)
fi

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

# A device SDK cannot run its ARM binaries on the builder. Share a native
# Blaze build across device targets, including parallel builds of both ABIs.
prepare_font_metadata() (
    if [[ -n ${KOBALT_CI_FONT_SHA256:-} && ${KOBALT_FONT_TABLE:-} == "$root/build/font-metadata/bundled_font_data.inc" ]]; then
        return 0
    fi
    # The release APK still needs the Android image. Use the host generator
    # when the native SDK is prepared, even for this cross-build.
    if [[ ${KOBALT_ANDROID_RELEASE:-0} == 1 && ${KOBALT_BUILD_BACKEND:-} != container ]] && kobuild_ready; then
        cd "$root"
        kobuild_environment
        prepare_kobuild_fonts
        mkdir -p build/font-metadata
        cmake -E copy_if_different "$KOBUILD_BUILD_ROOT/font-metadata/bundled_font_data.inc" build/font-metadata/
        return
    fi
    local image sdk_id
    image=${KOBALT_LINUX_IMAGE:-$(sh "$root/cmake/sdk-image.sh" linux)}
    sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}') || {
        echo "The Linux SDK is required for font inspection. Pull $image first." >&2
        exit 1
    }
    own_build_container "$root/build/font-run.XXXXXX"
    "$engine" run --pull=never --init --cpus "${KOBALT_DOCKER_CPUS:-$jobs}" \
        --cidfile "$container_run_dir/container.cid" --user "$(id -u):$(id -g)" \
        -e HOME=/tmp -e KOBALT_RESOLVED_VERSION -e KOBALT_CONTAINER_BUILD_ORIGIN \
        -v "$root:/work" -v "$cache:/dependency-cache" --workdir /work "$image" bash -euc '
            exec 9>build/font-metadata.lock
            flock 9
            build=build/font-metadata
            cmake --preset linux -B "$build" -DBUILD_TESTING=OFF -DKOBALT_FONT_TOOL_ONLY=ON \
                -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_DEPENDENCY_JOBS="$1" -DKOBALT_SDK_ID="$2"
            cmake --build "$build" --target kobalt-font-metadata --parallel "$1"
        ' bash "$jobs" "$sdk_id"
)
