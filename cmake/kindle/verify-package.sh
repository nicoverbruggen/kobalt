#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/cmake/kindle/target.sh"

glibc_compatible() {
    [[ "$1" =~ ^[0-9]+(\.[0-9]+)+$ ]] || return 1
    awk -v version="$1" 'BEGIN {
        n = split(version, parts, ".");
        if (parts[1] < 2) exit 0;
        if (parts[1] > 2 || parts[2] > 20) exit 1;
        if (parts[2] < 20) exit 0;
        for (i = 3; i <= n; ++i) if (parts[i] > 0) exit 1;
        exit 0;
    }'
}

glibc_library() {
    case "$1" in
        libc.so.6|libm.so.6|libdl.so.2|libpthread.so.0|librt.so.1|libutil.so.1|libresolv.so.2|libnsl.so.1|libanl.so.1|libcrypt.so.1|${interpreter##*/}) return 0 ;;
        *) return 1 ;;
    esac
}

fail() { echo "Kindle package verification failed: $*" >&2; exit 1; }

if [[ "${1:-}" == --self-test && $# == 1 ]]; then
    for version in 2.0 2.4 2.19 2.20 2.20.0; do
        glibc_compatible "$version" || fail "baseline parser rejected $version"
    done
    for version in 2.20.1 2.21 2.34 3.0 PRIVATE ABI_DT_RELR 2.invalid; do
        if glibc_compatible "$version"; then fail "baseline parser accepted $version"; fi
    done
    glibc_library libc.so.6 || fail 'libc whitelist'
    if glibc_library libatomic.so.1; then fail 'libatomic must be packaged'; fi
    echo 'Kindle package audit parser checks passed.'
    exit 0
fi

export DOCKER_CONFIG=${DOCKER_CONFIG:-"$root/build/kindle-sdk/docker-config"}
mkdir -p "$DOCKER_CONFIG"
archive_name=Kobalt-kindle-universal.zip
if [[ $# == 0 ]]; then
    source "$root/cmake/kobuild.sh"
    output=$root/build/kindle
    if use_kobuild kindle; then output=$root/build/kobuild/kindle; fi
    snapshot=$(mktemp -d "$output/verify-package.XXXXXX")
    trap 'cmake "-DPATHS=$snapshot" -P "$root/cmake/cleanup.cmake"' EXIT
    cp "$output/$archive_name" "$output/$archive_name.sha256" "$snapshot/"
    for target in kindle kindle-softfp; do
        KOBALT_KINDLE_TARGET=$target bash "$0" --runtime "$snapshot"
    done
    exit 0
fi
if [[ $# == 2 && $1 == --runtime ]]; then
    # The native SDK omits this test plugin. Read it from the pinned SDK
    # image without compiling a second copy of the reader.
    plugins=$root/build/$target/sdk-platforms
    if [[ ! -s $plugins/libqoffscreen.so ]]; then
        plugins=$2/$target
        mkdir -p "$plugins"
        sdk=$(sh "$root/cmake/sdk-image.sh" "$target")
        docker run --rm --pull=never --network=none --platform linux/amd64 --entrypoint cat \
            "$sdk" /sdk/qt/plugins/platforms/libqoffscreen.so > "$plugins/libqoffscreen.so"
    fi
    mkdir -p "$root/build/$target"
    image=$(bash "$root/cmake/kindle/sdk/prepare-runtime-image.sh")
    exec docker run --rm --pull=never --init \
        --label kobalt.purpose=kindle-userspace-check \
        -v "$2:/archive:ro" -v "$plugins:/platforms:ro" -v "$root:/work" -e KOBALT_KINDLE_TARGET="$target" -v "$root/build/$target-sdk:/fixture" \
        --workdir /work "$image" bash /work/cmake/kindle/verify-package.sh --inside
fi
[[ $# == 1 && "$1" == --inside && "$root" == /work ]] || {
    echo 'Usage: bash cmake/kindle/verify-package.sh [--self-test]' >&2
    exit 2
}

exec 9>/work/build/$target/application.lock
flock -n 9 || fail 'the Kindle output is already in use'
exec 8>/fixture/firmware-runtime.lock
flock -n 8 || fail 'the stock runtime fixture is being prepared'
archive=/archive/$archive_name
[[ -f "$archive" && -f "$archive.sha256" ]] || fail 'generate the experimental ZIP first'
(cd /archive && sha256sum --check --status "$archive_name.sha256") \
    || fail 'experimental ZIP checksum mismatch'
mkdir -p /work/build/$target/test-tmp
profile=$(mktemp -d /work/build/$target/test-tmp/arm-smoke.XXXXXX)
cleanup() { cmake "-DPATHS=$profile" -P /work/cmake/cleanup.cmake; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir -p "$profile/package"
(cd "$profile/package" && cmake -E tar xf "$archive") || fail 'cannot extract experimental ZIP'
[[ -s "$profile/package/Kobalt-build.json" ]] \
    || fail 'package provenance missing'
bundle=$profile/package/kobalt
app=$bundle/runtime/$runtime_abi
sysroot=/fixture/firmware-runtime
readelf=/usr/bin/readelf
[[ -x "$readelf" ]] || fail 'SDK readelf missing'
[[ -f "$sysroot/firmware.sha256" && $(cat "$sysroot/firmware.sha256") == \
    "$firmware_sha" ]] \
    || fail 'prepare the stock runtime first: bash cmake/kindle/sdk/prepare-runtime.sh'
(cd "$sysroot" && sha256sum --check --status files.sha256) || fail 'stock runtime checksum mismatch'
for binary in "$app/bin/kobalt" "$app/plugins/platforms/libqkindle.so"; do
    "$readelf" --file-header "$binary" >/dev/null || fail "missing or invalid ELF: $binary"
done
[[ -z "$(find "$app" -type l -print -quit)" ]] || fail 'package contains symlinks unsupported by USB storage'

count=0
while IFS= read -r -d '' binary; do
    if ! header=$("$readelf" --file-header "$binary" 2>/dev/null); then continue; fi
    count=$((count + 1))
    grep -Eq 'Class:[[:space:]]+ELF32' <<<"$header" || fail "not ELF32: $binary"
    grep -Eq 'Machine:[[:space:]]+ARM[[:space:]]*$' <<<"$header" || fail "not ARM: $binary"
    grep -Eq 'Data:.*little endian' <<<"$header" || fail "not little endian: $binary"
    grep -q "$abi ABI" <<<"$header" || fail "unexpected float ABI: $binary"
    dynamic=$("$readelf" --dynamic --wide "$binary")
    while IFS= read -r needed; do
        [[ -n "$needed" ]] || continue
        if [[ -f "$app/lib/$needed" ]]; then continue; fi
        glibc_library "$needed" || fail "unpackaged dependency $needed required by $binary"
        if [[ ! -f "$sysroot/lib/$needed" && ! -f "$sysroot/usr/lib/$needed" ]]; then
            fail "glibc dependency $needed absent from target sysroot"
        fi
    done < <(sed -n 's/.*(NEEDED).*\[\([^]]*\)\].*/\1/p' <<<"$dynamic")
    versions=$("$readelf" --version-info --wide "$binary")
    while IFS= read -r version; do
        glibc_compatible "$version" || fail "GLIBC_$version exceeds target baseline 2.20: $binary"
    done < <(awk '{ for (i = 1; i < NF; ++i) if ($i == "Name:" && $(i + 1) ~ /^GLIBC_/) {
        version = $(i + 1); sub(/^GLIBC_/, "", version); print version;
    }}' <<<"$versions" | sort -u)
done < <(find "$app/bin" "$app/lib" "$app/plugins" -type f -print0)

program_headers=$("$readelf" --program-headers --wide "$app/bin/kobalt")
grep -Fq "[Requesting program interpreter: $interpreter]" <<<"$program_headers" \
    || fail 'unexpected executable interpreter'
echo "ARM ELF audit passed: $count objects, dependency closure, $abi ABI, GLIBC <= 2.20."
bash /work/cmake/kindle/power-bridge-test.sh /work/build/$target/test-tmp

# The SDK offscreen plugin uses the same FreeType database as the device QPA.
# qemu-user executes ARM userspace; it does not emulate a Kindle kernel or EPDC.
[[ -s /platforms/libqoffscreen.so ]] || fail 'matching SDK offscreen plugin missing'
mkdir -p "$profile/tmp" "$profile/runtime"
chmod 700 "$profile/runtime"
log=/work/build/$target/arm-smoke.log
result=0
ulimit -c 0
timeout --signal=TERM --kill-after=10s 180s qemu-arm -cpu "$cpu" -L "$sysroot" \
    -E "LD_LIBRARY_PATH=$app/lib" \
    -E QT_QPA_PLATFORM=offscreen \
    -E QT_QPA_PLATFORM_PLUGIN_PATH=/platforms \
    -E "QT_PLUGIN_PATH=$app/plugins" \
    -E "QT_QPA_FONTDIR=$bundle/assets/fonts" \
    -E "TMPDIR=$profile/tmp" \
    -E "XDG_RUNTIME_DIR=$profile/runtime" \
    "$app/bin/kobalt" --assets "$bundle/assets" \
    --smoke-test --profile "$profile/data" --library /work/tests/fixtures \
    --book /work/tests/fixtures/trevelyans-type-tester.kepub.epub >"$log" 2>&1 || result=$?
cat "$log"
[[ "$result" == 0 ]] || fail "ARM userspace smoke exited $result; see build/$target/arm-smoke.log"
grep -q 'Kindle smoke passed:' "$log" || fail 'ARM app exited without the smoke completion marker'
[[ -s "$profile/data/config/kobalt.sqlite" ]] || fail 'ARM smoke did not create its SQLite profile'
echo 'ARM userspace smoke passed. This check does not exercise framebuffer, input, suspend or stock UI.'
