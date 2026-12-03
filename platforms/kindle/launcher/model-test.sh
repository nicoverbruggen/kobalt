#!/bin/sh
set -eu
directory=$(CDPATH='' cd "$(dirname "$0")" && pwd)
check_profile() {
    expected=$1
    shift
    for code do
        actual=$(sh "$directory/check-model.sh" "G00${code}1234567890")
        if [ "$actual" != "$expected" ]; then
            echo "Wrong display profile for supported model code $code" >&2
            exit 1
        fi
    done
}
check_profile mtk300 1Q0 1PX 1VD 21A 2BJ 2DK 22D 25T 23A 2AQ 2AP 1XH 22C 1LG 219 2BH
check_profile mtk300 33W 33X 346 349 3H3 3H5 3H8 3HA 3J5 3JS
check_profile mtk300 A89 3L2 3L3 3L4 3L5 3L6 3KM
check_profile mtk300 27J 2BL 263 227 2BM 23L 23M 270
check_profile mtk300 3V0 3V1 3X5 3UV 3X4 3X3 41E 410
check_profile zelda300 11L 0WQ 0WP 0WN 0WM 0WL
check_profile rex300 0PP 0T1 0T2 0T3 0T4 0T5 0T6 0T7 0TJ 0TK 0TL 0TM 0TN 102 103 16Q 16R 16S 16T 16U 16V
check_profile rex167 10L 0WF 0WG 0WH 0WJ 0VB
check_profile colorsoft300 3H9
# Scribe 3, other Colorsoft variants, Oasis 2, and malformed or unknown identifiers.
for serial in G004PG1234567890 G003H21234567890 G000LM1234567890 G00XXX1234567890 G001Q0 G001Q01234567890extra ''; do
    if sh "$directory/check-model.sh" "$serial" >/dev/null 2>&1; then
        echo 'Model gate accepted an unsupported or malformed identifier' >&2
        exit 1
    fi
done
echo 'Experimental model gate checks passed.'
