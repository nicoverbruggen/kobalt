#!/bin/sh
set -eu
directory=$(CDPATH='' cd "$(dirname "$0")" && pwd)
target=kindle-armhf
check_profile() {
    expected=$1
    shift
    for code do
        actual=$(sh "$directory/check-model.sh" "G00${code}1234567890" "$target")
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
check_profile colorsoft300 3H2 3H4 3H6 3H7 3H9 3JT 3J6 455 456 4EP 34X 3HB
check_profile colorsoft300 5R6 5R7 5R8 5R9 5RA 5RB 65R 65S 65T
check_profile scribe300 4PG 4PE 4PL 4F8 4FA 454
check_profile scribecolor300 4VX 4PF 4PH 4F9 4FB 46P
target=kindle-softfp
for prefix in B0 90; do
    for code in D4 5A D5 D6 D7 D8 F2 17 60 F4 F9 62 61 5F; do
        serial="${prefix}${code}123456789012"
        [ "$(sh "$directory/check-model.sh" "$serial" "$target")" = wario212 ]
        if sh "$directory/check-model.sh" "$serial" kindle-armhf >/dev/null 2>&1; then
            echo 'Hard-float runtime accepted a Paperwhite 2' >&2
            exit 1
        fi
    done
done
# This legacy serial embeds a newer Wario code at positions 4 to 6.
if sh "$directory/check-model.sh" B000G11234567890 "$target" >/dev/null 2>&1; then
    echo 'Legacy serial matched a modern model code' >&2
    exit 1
fi
check_profile wario300 0G1 0G2 0G4 0G5 0G6 0G7 0KB 0KC 0KD 0KE 0KF 0KG 0LK 0LL
check_profile zelda300 0LM 0LN 0LP 0LQ 0P1 0P2 0P6 0P7 0P8 0S1 0S2 0S3 0S4 0S7 0SA
if sh "$directory/check-model.sh" G001LG1234567890 kindle-softfp >/dev/null 2>&1; then
    echo 'Soft-float package accepted a hard-float model' >&2
    exit 1
fi
# Unknown models, wrong hard-float target, and malformed identifiers.
for serial in G004PX1234567890 GN45RC1234567890 G000LM1234567890 G00XXX1234567890 G001Q0 G001Q01234567890extra ''; do
    if sh "$directory/check-model.sh" "$serial" >/dev/null 2>&1; then
        echo 'Model gate accepted an unsupported or malformed identifier' >&2
        exit 1
    fi
done
echo 'Experimental model gate checks passed.'
