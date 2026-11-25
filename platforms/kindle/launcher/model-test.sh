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
check_profile mtk300 1Q0 1PX 1VD 21A 2BJ 2DK 22D 25T 23A 2AQ 2AP 1XH 22C
check_profile rex300 0PP 0T1 0T2 0T3 0T4 0T5 0T6 0T7 0TJ 0TK 0TL 0TM 0TN 102 103 16Q 16R 16S 16T 16U 16V
check_profile rex167 10L 0WF 0WG 0WH 0WJ 0VB
# Scribe, PW6, unknown and truncated identifiers.
for serial in G0027J1234567890 G0033W1234567890 G00XXX1234567890 G001Q0 G001Q01234567890extra ''; do
    if sh "$directory/check-model.sh" "$serial" >/dev/null 2>&1; then
        echo 'Model gate accepted an unsupported or malformed identifier' >&2
        exit 1
    fi
done
echo 'Experimental model gate checks passed.'
