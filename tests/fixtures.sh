#!/bin/bash
set -euo pipefail
suite=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
desktop=$(dirname "$suite")
source "$desktop/toolchain.sh"
umask 077
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-fixture.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
fixture() {
    if [[ -z ${RBD_ORACLE:-} ]]; then
        select_compiler
        local pkg
        pkg=$(mktemp -d "$work/pkg.XXXXXXXX")
        export RBD_ORACLE=$pkg/oracle
        cp "$suite"/oracle/*.blood "$pkg/"
        (cd "$pkg" && bounded_child 120 "$compiler" build --release --opt z -o "$RBD_ORACLE" >&2)
    fi
    "$RBD_ORACLE" "$@"
}
# Files keep NUL and trailing newline bytes intact.
size() { local n; n=$(wc -c <"$1"); printf '%d\n' "$n"; }
same() { cmp "$1" "$2"; }
different() { local rc=0; cmp -s "$1" "$2" || rc=$?; [[ $rc == 1 ]]; }
span() {
    local file=$1 start=$2 amount=$3
    tail -c "+$((start+1))" "$file" | { head -c "$amount"; cat >/dev/null; }
}
octet() { printf "\\$(printf '%03o' "$(($1 & 255))")"; }
words() { local n; for n do octet "$((n >> 8))"; octet "$n"; done; }
expect_png() {
    local name=$1 w=$2 h=$3 digest
    shift 3
    bounded 30 "$@" >"$work/first.png"
    bounded 30 "$@" >"$work/second.png"
    same "$work/first.png" "$work/second.png"
    fixture png "$w" "$h" <"$work/first.png"
    same "$work/first.png" "$suite/golden/$name.png"
    digest=$(sha_file "$work/first.png")
    printf 'PNG %-18s %dx%3d %8dB sha256:%.16s deterministic+valid\n' "$name" "$w" "$h" "$(size "$work/first.png")" "$digest"
}
