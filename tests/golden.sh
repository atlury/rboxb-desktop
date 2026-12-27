#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
if [[ $1 == --check ]]; then
    [[ $# == 4 ]]
    fixture png "$3" "$4" <"$2"
    exit 0
fi
mkdir -p "$suite/golden"
expect_png classic-light 640 400 "$1"
for name in classic-dark beos-light beos-dark; do expect_png "$name" 640 400 "$1" "$name"; done
expect_png classic-light-2x 1280 800 "$1" classic-light 2x
echo 'Verified 5 golden PNG frames (independent CRC-32 + zlib + Paeth)'
