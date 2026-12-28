#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/../toolchain.sh"
suite=$(cd "$(dirname "$0")" && pwd -P)
frame=$(mktemp)
trap 'trap "" HUP INT TERM; rm -f -- "$frame"' EXIT
trap 'exit 1' HUP INT TERM
compare() {
    local label=$1 hash
    shift
    bounded 30 "$@" >"$frame"
    cmp "$frame" "$suite/golden/$label.png"
    hash=$(sha_file "$frame")
    printf 'BIT-IDENTICAL %-18s %6dB sha256:%.16s (macOS arm64 == Linux x86_64)\n' "$label" "$(wc -c <"$frame")" "$hash"
}
compare classic-light "$1/rbd-render"
for name in classic-dark beos-light beos-dark; do compare "$name" "$1/rbd-render" "$name"; done
compare classic-light-2x "$1/rbd-render" classic-light 2x
compare agent-screen-1 "$1/olo-screen" --look
compare desk-suite "$1/rbd-desk" --look
