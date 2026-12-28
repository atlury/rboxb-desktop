#!/bin/sh
# Thin swappable macOS host preview adapter — keeps all Blood binaries pure & libSystem-only.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
MODE=${1:-desk}
umask 077
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-preview.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
OUT="$work/preview.png"
case "$MODE" in
    classic|classic-light) "$ROOT/bin/rbd-render" classic-light > "$OUT" ;;
    classic-dark) "$ROOT/bin/rbd-render" classic-dark > "$OUT" ;;
    beos|beos-light) "$ROOT/bin/rbd-render" beos-light > "$OUT" ;;
    beos-dark) "$ROOT/bin/rbd-render" beos-dark > "$OUT" ;;
    2x) "$ROOT/bin/rbd-render" classic-light 2x > "$OUT" ;;
    agent) "$ROOT/bin/olo-screen" --look > "$OUT" ;;
    desk) "$ROOT/bin/rbd-desk" --look > "$OUT" ;;
    *) echo "Usage: $0 [classic-light|classic-dark|beos-light|beos-dark|2x|agent|desk]" >&2; exit 2 ;;
esac
echo "Rendered $OUT ($(wc -c < "$OUT" | tr -d ' ') bytes)"
if [ "$(uname -s)" = "Darwin" ] && [ "${RBD_NO_OPEN:-0}" != "1" ]; then
    /usr/bin/open -a Preview "$OUT"
fi
# The printed path is the output. Preview may open it asynchronously.
trap - EXIT HUP INT TERM
