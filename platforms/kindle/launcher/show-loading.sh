#!/bin/sh

message='Opening Kobalt…'
fbink=/mnt/us/libkh/bin/fbink
[ -x "$fbink" ] || fbink=fbink
font=/mnt/us/kobalt/assets/fonts/IBMPlexSans-Regular.ttf
# Older scriptlet installations can still display plain stdout through FBInk.
"$fbink" -q -c -m -M -t "regular=$font,size=15" "$message" >/dev/null 2>&1 ||
    "$fbink" -q -c -m -M "$message" >/dev/null 2>&1 ||
    printf '%s\n' "$message"
