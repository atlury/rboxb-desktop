#!/bin/bash
# Deterministic newc archive in the Linux build container.
set -euo pipefail
export LC_ALL=C
pad() {
    case $(($1 % 4)) in 1) printf '\0\0\0';; 2) printf '\0\0';; 3) printf '\0';; esac
}
header() {
    local namesize=$((${#1}+1))
    (( namesize <= 4294967295 && $5 <= 4294967295 ))
    printf '070701%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%s\0' \
        "$2" "$3" 0 0 "$4" 0 "$5" 0 0 0 0 "$namesize" 0 "$1"
    pad $((110+namesize))
}
archive() (
    cd -- "$1"
    local inode=1 path mode links size
    while IFS= read -r -d '' path; do
        read -r mode links size < <(stat -c '%f %h %s' -- "$path")
        if [[ -d $path && ! -L $path ]]; then size=0; fi
        header "${path#./}" "$inode" "0x$mode" "$links" "$size"
        if [[ -L $path ]]; then readlink -n -- "$path"
        elif [[ -f $path ]]; then cat -- "$path"
        elif [[ ! -d $path ]]; then echo "Unsupported initramfs node $path" >&2; exit 1
        fi
        pad "$size"
        inode=$((inode+1))
    done
    header 'TRAILER!!!' 0 0 1 0
)
source "$(dirname "$0")/../tests/fixtures.sh"
tmp=$(mktemp "$2.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"; rm -f -- "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
(cd -- "$1" && find . -mindepth 1 -print0) | sort -z | archive "$1" >"$work/initrd"
fixture gzip <"$work/initrd" >"$tmp"
mv -f -- "$tmp" "$2"
