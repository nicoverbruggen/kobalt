#!/bin/sh
# Run in the prepared Kobo SDK. Check the installer and the reader payload.
set -eu
[ "$#" -eq 2 ] || [ "$#" -eq 3 ] || { echo 'Usage: check-package.sh PACKAGE qt5|qt6 [NM]' >&2; exit 2; }
package=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
case "$2" in
    qt5) installer=KoboRoot.tgz; member=usr/local/Kobo/imageformats/libkobalt.so ;;
    qt6) installer=Kobo.tgz; member=imageformats/libkobalt.so ;;
    *) echo 'Expected qt5 or qt6' >&2; exit 2 ;;
esac
scratch=$(mktemp -d "${package%/*}/package-check.XXXXXX")
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
(cd "$scratch" && cmake -E tar xf "$package" ".kobo/$installer")
mv "$scratch/.kobo/$installer" "$scratch/library.tgz"
[ "$(tar -tzf "$scratch/library.tgz")" = "$member" ] || { echo 'Unexpected system archive members' >&2; exit 1; }
metadata=$(tar --numeric-owner -tvzf "$scratch/library.tgz" | awk '{print $1 " " $2}')
[ "$metadata" = '-rwxr-xr-x 0/0' ] || { echo "Invalid library permissions or ownership: $metadata" >&2; exit 1; }
echo "PASS: $installer contains only $member, mode 0755, owner 0:0"

current=.adds/kobalt/releases/current
cmake -E tar tf "$package" > "$scratch/members"
awk -v path="$current/manifest.json" '$0 == path { count++ } END { exit count != 1 }' "$scratch/members" || {
    echo 'Expected one release manifest' >&2
    exit 1
}
libraries=$(awk -v prefix="$current/package/libraries/" 'index($0, prefix) == 1 && $0 !~ /\/$/' "$scratch/members")
[ "$libraries" = "$current/package/libraries/kobalt.so" ] || { echo 'Unexpected SD library contents' >&2; exit 1; }
echo 'PASS: release manifest and single SD payload'

# The SDK build supplies its target nm. The archive-only fixture has no ELF payload.
if [ "$#" -eq 3 ]; then
    (cd "$scratch" && cmake -E tar xf "$package" "$libraries")
    "$3" -D -C --defined-only "$scratch/$libraries" > "$scratch/exports"
    grep -q ' T kobalt_book_menu$' "$scratch/exports" || { echo 'Missing book menu hook' >&2; exit 1; }
    if grep -Eq ' T kobalt::ZipResource(Index)?::' "$scratch/exports"; then
        echo 'Reader exports the updater ZIP implementation' >&2
        exit 1
    fi
    echo 'PASS: reader exports the book menu hook and keeps ZIP methods private'
fi
